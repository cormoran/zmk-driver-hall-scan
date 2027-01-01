import { WritableStream } from "node:stream/web";
import { connectSerial } from "@cormoran/zmk-studio-react-hook";
import { connectWebUsb, usbConnector } from "../src/usb";

Object.assign(globalThis, { WritableStream });

function pair(id: number, name = "") {
  return [
    {
      interfaceNumber: id,
      alternates: [
        {
          alternateSetting: 0,
          interfaceClass: 2,
          interfaceSubclass: 2,
          interfaceName: name,
        },
      ],
    },
    {
      interfaceNumber: id + 1,
      alternates: [
        {
          alternateSetting: 0,
          interfaceClass: 10,
          endpoints: ["in", "out"].map((direction) => ({
            direction,
            type: "bulk",
            packetSize: 4,
            endpointNumber: id + 1,
          })),
        },
      ],
    },
  ];
}
function fixture(interfaces = pair(0)) {
  const device = {
    opened: false,
    configuration: { interfaces },
    open: jest.fn(async () => {
      device.opened = true;
    }),
    close: jest.fn(async () => {
      device.opened = false;
    }),
    claimInterface: jest.fn().mockResolvedValue(undefined),
    releaseInterface: jest.fn().mockResolvedValue(undefined),
    controlTransferOut: jest.fn().mockResolvedValue({ status: "ok" }),
    transferIn: jest.fn().mockImplementation(() => new Promise(() => {})),
    transferOut: jest.fn(async (_id: number, packet: Uint8Array) => ({
      status: "ok",
      bytesWritten: packet.length,
    })),
    clearHalt: jest.fn().mockResolvedValue(undefined),
  };
  const requestDevice = jest.fn().mockResolvedValue(device);
  Object.defineProperty(navigator, "usb", {
    configurable: true,
    value: { requestDevice },
  });
  return { device, requestDevice };
}

afterEach(() => {
  for (const name of ["usb", "serial", "userAgent"])
    Reflect.deleteProperty(navigator, name);
});

test("WebUSB is selected on Android Chrome and USB-only browsers without opening a picker", () => {
  const { requestDevice } = fixture();
  expect(usbConnector()).toBe(connectWebUsb);
  Object.defineProperty(navigator, "serial", {
    configurable: true,
    value: { requestPort: jest.fn() },
  });
  expect(usbConnector()).toBe(connectSerial);
  Object.defineProperty(navigator, "userAgent", {
    configurable: true,
    value: "Android Chrome/141.0",
  });
  expect(usbConnector()).toBe(connectWebUsb);
  expect(requestDevice).not.toHaveBeenCalled();
});

test("dual ACM chooses the second port, retries after control claim and releases both", async () => {
  const { device } = fixture([...pair(0), ...pair(2)]);
  device.claimInterface.mockRejectedValueOnce(
    new DOMException("busy", "NetworkError")
  );
  const t = await connectWebUsb();
  expect(device.claimInterface.mock.calls).toEqual([[3], [2], [3]]);
  expect(device.controlTransferOut).toHaveBeenCalledWith(
    expect.objectContaining({ index: 2, request: 34, value: 3 })
  );
  await t.writable.getWriter().write(new Uint8Array([1, 2, 3, 4, 5]));
  expect(device.transferOut.mock.calls).toEqual([
    [3, new Uint8Array([1, 2, 3, 4])],
    [3, new Uint8Array([5])],
  ]);
  await t.readable.cancel();
  expect(device.controlTransferOut).toHaveBeenLastCalledWith(
    expect.objectContaining({ index: 2, request: 34, value: 0 })
  );
  expect(device.releaseInterface.mock.calls).toEqual([[3], [2]]);
  expect(device.close).toHaveBeenCalledTimes(1);
});

test("named Studio wins, input stalls recover and only initial noise is skipped", async () => {
  const { device } = fixture([...pair(0, "Studio RPC"), ...pair(2)]);
  const data = (bytes: number[]) => ({
    status: "ok",
    data: new DataView(new Uint8Array(bytes).buffer),
  });
  device.transferIn
    .mockResolvedValueOnce({ status: "stall" })
    .mockResolvedValueOnce(data([7]))
    .mockResolvedValueOnce(data([8, 171, 2]))
    .mockResolvedValueOnce(data([3, 173]));
  const t = await connectWebUsb();
  const r = t.readable.getReader();
  expect((await r.read()).value).toEqual(new Uint8Array([171, 2]));
  expect((await r.read()).value).toEqual(new Uint8Array([3, 173]));
  expect(device.clearHalt).toHaveBeenCalledWith("in", 1);
  await r.cancel();
});

test("a denied interface does not trigger a retry", async () => {
  const { device } = fixture();
  device.claimInterface.mockRejectedValueOnce(
    new DOMException("denied", "SecurityError")
  );
  await expect(connectWebUsb()).rejects.toThrow(/claimInterface\(1\).*denied/);
  expect(device.claimInterface).toHaveBeenCalledTimes(1);
  expect(device.close).toHaveBeenCalledTimes(1);
});

test("aborted session releases before reopen and a short write closes the new session", async () => {
  const { device } = fixture();
  const t = await connectWebUsb();
  t.abortController.abort();
  const next = await connectWebUsb();
  expect(device.close.mock.invocationCallOrder[0]).toBeLessThan(
    device.open.mock.invocationCallOrder[1]
  );
  device.transferOut.mockResolvedValueOnce({ status: "ok", bytesWritten: 0 });
  await expect(
    next.writable.getWriter().write(new Uint8Array([9]))
  ).rejects.toThrow(/WebUSB OUT/);
  expect(device.close).toHaveBeenCalledTimes(2);
});
