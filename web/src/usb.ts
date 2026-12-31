/// <reference types="w3c-web-usb" />
import { connectSerial } from "@cormoran/zmk-studio-react-hook";
import type { RpcTransport } from "@zmkfirmware/zmk-studio-ts-client/transport/index";

// Keep the picker behind a user gesture. Only Web Serial can reconnect silently.
export function usbConnector() {
  const api = navigator as Navigator & { serial?: { requestPort?: unknown } };
  const serial = typeof api.serial?.requestPort === "function";
  const androidChrome =
    /\bAndroid\b/i.test(navigator.userAgent) &&
    /\bChrome\//i.test(navigator.userAgent);
  if (
    typeof navigator.usb?.requestDevice === "function" &&
    (androidChrome || !serial)
  )
    return connectWebUsb;
  return serial ? connectSerial : undefined;
}

// A debug build can expose two ACM ports, console first and Studio second.
// Never send RPC frames to HID, storage or unrelated vendor interfaces.
function studioPort(interfaces: USBInterface[]) {
  const ports = [];
  for (const entry of interfaces) {
    for (const alt of entry.alternates) {
      if (alt.interfaceClass !== 10) continue;
      const bulk = alt.endpoints.filter(
        (ep) => ep.type === "bulk" && ep.packetSize > 0
      );
      const rx = bulk.find((ep) => ep.direction === "in");
      const tx = bulk.find((ep) => ep.direction === "out");
      if (!rx || !tx) continue;
      const id = entry.interfaceNumber;
      const control = interfaces
        .find((i) => i.interfaceNumber === id - 1)
        ?.alternates.find(
          (a) =>
            a.alternateSetting === 0 &&
            a.interfaceClass === 2 &&
            a.interfaceSubclass === 2
        );
      ports.push({
        id,
        rx,
        tx,
        alt: alt.alternateSetting,
        acm: control ? id - 1 : undefined,
        name: [control?.interfaceName, alt.interfaceName].join(" "),
      });
      break;
    }
  }
  const named = ports.find((p) => /studio|\brpc\b/i.test(p.name));
  if (named) return named;
  const available = ports
    .filter((p) => !/shell|console|logg|debug/i.test(p.name))
    .sort((a, b) => a.id - b.id);
  if (!available.length)
    throw new Error("Studio 用の USB CDC ポートがありません。");
  return available.length === 2 && available.every((p) => p.acm !== undefined)
    ? available[1]
    : available[0];
}

const pendingClose = new WeakMap<USBDevice, Promise<void>>();

export async function connectWebUsb(): Promise<RpcTransport> {
  let step = "機器選択";
  let device: USBDevice;
  try {
    device = await navigator.usb.requestDevice({
      filters: [{ classCode: 2 }, { classCode: 10 }],
    });
  } catch (error) {
    throw new Error(
      "WebUSB: " +
        (error instanceof DOMException && error.name === "NotFoundError"
          ? "機器が選択されませんでした。"
          : String(error)),
      { cause: error }
    );
  }
  await pendingClose.get(device);
  const claimed = new Set<number>();
  const abortController = new AbortController();
  const { signal } = abortController;
  let active: number | undefined;

  async function claim(id: number) {
    if (claimed.has(id)) return;
    step = `claimInterface(${id})`;
    await device.claimInterface(id);
    claimed.add(id);
  }

  function lines(index: number, value: number) {
    return device.controlTransferOut({
      requestType: "class",
      recipient: "interface",
      request: 0x22,
      index,
      value,
    });
  }

  async function release() {
    if (active !== undefined) await lines(active, 0).catch(() => {});
    for (const id of [...claimed].reverse()) {
      await device.releaseInterface(id).catch(() => {});
    }
    // Android may still be completing a cancelled bulk read.
    for (let i = 0; device.opened; i++) {
      try {
        await device.close();
        return;
      } catch (error) {
        if (i === 9) {
          console.warn("WebUSB close", error);
          return;
        }
        await new Promise((resolve) => setTimeout(resolve, 50));
      }
    }
  }

  let closing: Promise<void> | undefined;
  function stop() {
    if (!closing) {
      closing = Promise.resolve().then(release);
      pendingClose.set(device, closing);
      abortController.abort();
    }
    return closing;
  }

  try {
    step = "open";
    await device.open();
    step = "CDC";
    if (!device.configuration && device.configurations.length)
      await device.selectConfiguration(
        device.configurations[0].configurationValue
      );
    const { id, acm, rx, tx, alt } = studioPort(
      device.configuration?.interfaces ?? []
    );
    try {
      await claim(id);
    } catch (error) {
      // Some Android USB stacks need the ACM control interface claimed first.
      if (
        acm === undefined ||
        !(error instanceof DOMException) ||
        error.name !== "NetworkError"
      )
        throw error;
      await claim(acm);
      await claim(id);
    }
    if (alt) {
      step = "selectAlternateInterface";
      await device.selectAlternateInterface(id, alt);
    }
    // Some devices only expose the data interface. Control requests are optional.
    if (
      acm !== undefined &&
      (await claim(acm).then(
        () => true,
        () => false
      ))
    ) {
      const coding = new Uint8Array(7);
      new DataView(coding.buffer).setUint32(0, 12500, true);
      coding[6] = 8; // 8N1
      await device
        .controlTransferOut(
          {
            requestType: "class",
            recipient: "interface",
            index: acm,
            request: 0x20,
            value: 0,
          },
          coding
        )
        .catch(() => {});
      if ((await lines(acm, 3).catch(() => null))?.status === "ok")
        active = acm;
    }

    let starting = true;
    const readable = new ReadableStream<Uint8Array>({
      start(controller) {
        signal.addEventListener(
          "abort",
          () => {
            try {
              controller.close();
            } catch {
              /* already cancelled or errored */
            }
            void stop();
          },
          { once: true }
        );
      },
      async pull(controller) {
        try {
          while (!signal.aborted) {
            const { status, data } = await device.transferIn(
              rx.endpointNumber,
              rx.packetSize
            );
            if (signal.aborted) return;
            if (status === "stall") {
              await device.clearHalt("in", rx.endpointNumber);
              continue;
            }
            if (status !== "ok") throw new Error("WebUSB IN: " + status);
            if (!data?.byteLength) continue;
            const packet = new Uint8Array(
              data.buffer,
              data.byteOffset,
              data.byteLength
            );
            // Ignore boot messages only before the first Studio frame.
            const start = starting ? packet.indexOf(0xab) : 0;
            if (start === -1) continue;
            starting = false;
            controller.enqueue(packet.subarray(start));
            return;
          }
        } catch (error) {
          if (!signal.aborted) {
            controller.error(error);
            await stop();
          }
        }
      },
      cancel: stop,
    });
    const writable = new WritableStream<Uint8Array>({
      async write(bytes) {
        try {
          for (let pos = 0; pos < bytes.length; pos += tx.packetSize) {
            signal.throwIfAborted();
            const packet = bytes.slice(pos, pos + tx.packetSize);
            const { status, bytesWritten } = await device.transferOut(
              tx.endpointNumber,
              packet
            );
            if (status === "stall")
              await device.clearHalt("out", tx.endpointNumber);
            if (status !== "ok" || bytesWritten !== packet.length)
              throw new Error(
                "WebUSB OUT: " +
                  status +
                  " (" +
                  bytesWritten +
                  "/" +
                  packet.length +
                  ")"
              );
          }
        } catch (error) {
          await stop();
          throw error;
        }
      },
      abort: stop,
      close: stop,
    });
    return {
      label: device.productName || "WebUSB",
      readable,
      writable,
      abortController,
    };
  } catch (error) {
    if (device.opened) await stop();
    throw new Error(`WebUSB ${step}: ${String(error)}`, { cause: error });
  }
}
