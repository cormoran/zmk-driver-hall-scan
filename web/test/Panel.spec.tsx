import {
  act,
  fireEvent,
  render,
  screen,
  waitFor,
} from "@testing-library/react";
import {
  createConnectedMockZMKApp,
  ZMKAppProvider,
} from "@cormoran/zmk-studio-react-hook/testing";
import { call_rpc } from "@zmkfirmware/zmk-studio-ts-client";
import { LockState } from "@zmkfirmware/zmk-studio-ts-client/core";
import { Panel } from "../src/App";
import {
  Request,
  Response,
  Snapshot,
  Tuning,
} from "../src/proto/cormoran/hall/hall";

jest.mock("@zmkfirmware/zmk-studio-ts-client", () => ({
  create_rpc_connection: jest.fn(),
  call_rpc: jest.fn(),
  MetaError: class extends Error {},
}));

function setup(
  locked = false,
  override?: Response,
  layout = false,
  motion = false
) {
  const app = createConnectedMockZMKApp({ subsystems: ["cormoran__hall"] });
  // Deliberately return a fresh object on every render.
  const find = app.findSubsystem;
  app.findSubsystem = (id) => ({ ...find(id)! });
  const requests: NonNullable<Request["requestType"]>[] = [];
  let profile = Tuning.create({
    hysteresis: 2,
    curve25: 25,
    curve50: 50,
    curve75: 75,
  });
  const overrides = new Map<number, Partial<Tuning>>();
  (call_rpc as jest.Mock).mockImplementation(async (_, req) => {
    if (req.keymap) {
      if (!layout) return {};
      return {
        keymap: {
          getPhysicalLayouts: {
            activeLayoutIndex: 0,
            layouts: [
              {
                name: "Test layout",
                keys: [
                  {
                    x: 200,
                    y: 100,
                    width: 125,
                    height: 100,
                    r: 4500,
                    rx: 250,
                    ry: 150,
                  },
                ],
              },
            ],
          },
          getKeymap: {
            layers: [
              {
                id: 0,
                name: "Base",
                bindings: [
                  motion
                    ? { behaviorId: 19, param1: 0, param2: 0 }
                    : { behaviorId: 1, param1: 0x70004 },
                  { behaviorId: 1, param1: 0x70005 },
                ],
              },
            ],
          },
        },
      };
    }
    if (req.behaviors?.getBehaviorDetails?.behaviorId === 15)
      throw new Error("missing metadata");
    if (req.behaviors)
      return {
        behaviors: {
          listAllBehaviors: { behaviors: [12, 15, 19] },
          getBehaviorDetails:
            req.behaviors.getBehaviorDetails?.behaviorId === 19
              ? {
                  displayName: "Hall Move",
                  metadata: [
                    {
                      param1: [
                        { constant: 3, name: "Pointer" },
                        { constant: 9, name: "Fine" },
                        { constant: 0, name: "Hall Pointer" },
                      ],
                      param2: [
                        { constant: 0, name: "+X" },
                        { constant: 3, name: "-Y" },
                        { constant: 4, name: "Wheel Up" },
                        { constant: 5, name: "Wheel Down" },
                        { constant: 6, name: "Wheel Right" },
                        { constant: 7, name: "Wheel Left" },
                      ],
                    },
                  ],
                }
              : {
                  displayName: "Key Press",
                  metadata: [{ param1: [{ hidUsage: {} }] }],
                },
        },
      };
    if (req.core)
      return {
        core: {
          getLockState: locked
            ? LockState.ZMK_STUDIO_CORE_LOCK_STATE_LOCKED
            : LockState.ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED,
        },
      };
    const request = Request.decode(req.custom.call.payload).requestType!;
    requests.push(request);
    if (request.$case === "getTuning" || request.$case === "setTuning") {
      const { key } = request.value;
      if (request.$case === "setTuning") {
        const { tuning } = request.value;
        if (!tuning) overrides.delete(key);
        else if (!key) profile = tuning;
        else
          overrides.set(key, { press: tuning.press, release: tuning.release });
      }
      const value = {
        overridden: overrides.has(key),
        tuning: { ...profile, ...overrides.get(key) },
      };
      return {
        custom: {
          call: {
            payload: Response.encode(
              override ?? { responseType: { $case: request.$case, value } }
            ).finish(),
          },
        },
      };
    }
    const response: Response =
      request.$case !== "get" &&
      request.$case !== "set" &&
      request.$case !== "clear"
        ? { responseType: request }
        : {
            responseType: {
              $case: request.$case,
              value: {
                thresholds: {
                  primary: request.$case === "set" ? request.value.primary : 25,
                  globalPrimary: 25,
                  polarity:
                    request.$case === "set" ? request.value.polarity : 0,
                  globalPolarity: 0,
                  primaryOverridden:
                    request.$case === "set" && !!request.value.primary,
                  extra:
                    request.$case === "set" ? request.value.extra : undefined,
                  overridden: request.$case === "set" && request.value.key > 0,
                  persistent: true,
                },
              },
            },
          };
    return {
      custom: {
        call: { payload: Response.encode(override ?? response).finish() },
      },
    };
  });
  render(
    <ZMKAppProvider value={app}>
      <Panel />
    </ZMKAppProvider>
  );
  const callback = (type: string) =>
    (app.onNotification as jest.Mock).mock.calls.findLast(
      ([s]) => s.type === type
    )![0].callback;
  return { requests, callback };
}

it("clears the selected key when Studio locks again", async () => {
  const { callback } = setup();
  await screen.findByText("25%");
  fireEvent.change(screen.getByLabelText("設定対象"), {
    target: { value: "41" },
  });
  expect(screen.getByLabelText("設定対象")).toHaveValue("41");
  act(() =>
    callback("core")({
      lockStateChanged: LockState.ZMK_STUDIO_CORE_LOCK_STATE_LOCKED,
    })
  );
  await screen.findByText(/Studio のロックを解除/);
  act(() =>
    callback("core")({
      lockStateChanged: LockState.ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED,
    })
  );
  await screen.findByText("25%");
  expect(screen.getByLabelText("設定対象")).toHaveValue("0");
});

it("waits for unlock and loads once despite re-renders", async () => {
  const { requests, callback } = setup(true);
  await screen.findByText(/Studio のロックを解除/);
  expect(requests).toHaveLength(0);
  act(() =>
    callback("core")({
      lockStateChanged: LockState.ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED,
    })
  );
  await screen.findByText("25%");
  fireEvent.change(screen.getByLabelText("標準閾値"), {
    target: { value: "24" },
  });
  await act(async () => {
    await new Promise((resolve) => setTimeout(resolve, 30));
  });
  expect(requests).toHaveLength(1);
  expect(requests[0]).toMatchObject({ $case: "get", value: { key: 0 } });
});

it("edits global and individual thresholds then removes the override", async () => {
  const { requests } = setup();
  fireEvent.change(await screen.findByLabelText("標準閾値"), {
    target: { value: "3" },
  });
  fireEvent.click(screen.getByText("全体に適用"));
  await screen.findByText("設定を反映しました");
  expect(requests.at(-1)).toMatchObject({
    $case: "set",
    value: {
      key: 0,
      primary: 3,
    },
  });
  fireEvent.change(screen.getByLabelText("設定対象"), {
    target: { value: "41" },
  });
  fireEvent.click(await screen.findByLabelText("標準閾値を上書き"));
  fireEvent.click(await screen.findByText("個別に適用"));
  await screen.findByText("個別設定を使用中");
  expect(requests.at(-1)).toMatchObject({
    $case: "set",
    value: {
      key: 41,
      primary: 25,
    },
  });
  fireEvent.click(screen.getByText("共通設定に戻す"));
  await screen.findByText("共通設定に戻しました");
  expect(requests.at(-1)).toMatchObject({ $case: "clear", value: { key: 41 } });
});

it("can override polarity alone and restore inheritance", async () => {
  const { requests } = setup();
  const label = "磁気スイッチの極性";
  fireEvent.change(await screen.findByLabelText(label), {
    target: { value: "1" },
  });
  fireEvent.click(screen.getByText("全体に適用"));
  await screen.findByText("設定を反映しました");
  expect(requests.at(-1)).toMatchObject({
    $case: "set",
    value: { key: 0, primary: 25, polarity: 1 },
  });
  fireEvent.change(screen.getByLabelText("設定対象"), {
    target: { value: "41" },
  });
  fireEvent.change(await screen.findByLabelText(label), {
    target: { value: "3" },
  });
  fireEvent.click(screen.getByText("個別に適用"));
  await screen.findByText("個別設定を使用中");
  expect(requests.at(-1)).toMatchObject({
    $case: "set",
    value: { key: 41, primary: 0, polarity: 3 },
  });
  fireEvent.change(screen.getByLabelText(label), { target: { value: "0" } });
  fireEvent.click(screen.getByText("個別に適用"));
  await screen.findByText("共通設定に戻しました");
  expect(requests.at(-1)).toMatchObject({ $case: "clear", value: { key: 41 } });
});

it("merges snapshots, clears released keys, renews only while monitoring", async () => {
  const { requests, callback } = setup();
  await screen.findByText("25%");
  jest.useFakeTimers();
  try {
    fireEvent.change(screen.getByLabelText("通知する押し込み量"), {
      target: { value: "20" },
    });
    fireEvent.change(screen.getByLabelText("通知間隔"), {
      target: { value: "100" },
    });
    fireEvent.click(screen.getByText("通知を開始"));
    await screen.findByText("通知を停止");
    expect(requests.at(-1)).toMatchObject({
      $case: "stream",
      value: {
        enabled: true,
        floor: 20,
        intervalMs: 100,
      },
    });
    const send = (firstKey: number, ...levels: number[]) =>
      act(() =>
        callback("custom")({
          payload: Snapshot.encode(
            Snapshot.create({
              firstKey,
              levels: Uint8Array.from(levels),
              contacts: Uint8Array.of(firstKey === 1 ? 1 : 3),
            })
          ).finish(),
        })
      );
    send(1, 20, 255);
    send(41, 95, 254);
    expect(screen.getByText("20%")).toBeVisible();
    expect(screen.getByText("標準＋追加")).toBeVisible();
    expect(screen.getByText("95%")).toBeVisible();
    expect(screen.getByText(/校正・配線/)).toBeVisible();
    send(1, 255, 255);
    expect(screen.queryByText("20%")).not.toBeInTheDocument();
    expect(screen.getByText("95%")).toBeVisible();
    await act(async () => {
      await jest.advanceTimersByTimeAsync(4000);
    });
    expect(
      requests.filter((r) => r.$case === "stream" && r.value.enabled)
    ).toHaveLength(2);
    expect(screen.queryByText("95%")).not.toBeInTheDocument();
    send(41, 95);
    fireEvent.click(screen.getByText("通知を停止"));
    await waitFor(() => expect(screen.getByText("通知を開始")).toBeVisible());
    await act(async () => {
      await jest.advanceTimersByTimeAsync(11000);
    });
    expect(requests.at(-1)).toMatchObject({
      $case: "stream",
      value: {
        enabled: false,
      },
    });
    expect(screen.queryByText("95%")).not.toBeInTheDocument();
  } finally {
    jest.useRealTimers();
  }
});

it("reports firmware errors", async () => {
  setup(false, { responseType: { $case: "error", value: { code: -22 } } });
  expect(await screen.findByRole("alert")).toHaveTextContent("-22");
});

it("rejects a stream acknowledgement in place of a get response", async () => {
  setup(false, {
    responseType: {
      $case: "stream",
      value: { enabled: true, floor: 10, intervalMs: 50 },
    },
  });
  expect(await screen.findByRole("alert")).toHaveTextContent(
    "応答が一致しません"
  );
});

it("maps the peripheral through Studio and displays live depth and calibration", async () => {
  const { requests, callback } = setup(false, undefined, true);
  await screen.findByText("Test layout");
  const send = (page: Partial<Snapshot>) =>
    act(() =>
      callback("custom")({
        payload: Snapshot.encode(Snapshot.create(page)).finish(),
      })
    );
  const sensors = Uint8Array.from([
    0xdc, 5, 232, 3, 184, 11, 0, 0, 25, 0, 0, 0,
  ]);
  send({ firstKey: 41, count: 1, sensors, pendingKey: 41 });
  expect(screen.getByText(/磁気入力を停止/)).toBeVisible();
  const key = screen.getByRole("button", { name: "キー 41 A" });
  expect(key).toHaveAttribute(
    "transform",
    "rotate(45 250 150) translate(200 100)"
  );
  fireEvent.click(key);
  expect(screen.getByLabelText("設定対象")).toHaveValue("41");
  fireEvent.click(screen.getByText("通知を開始"));
  await screen.findByText("通知を停止");
  send({ firstKey: 41, levels: Uint8Array.from([62]) });
  expect(key.querySelector("[data-level]")).toHaveAttribute("data-level", "62");
  fireEvent.click(screen.getByText("生 ADC・校正"));
  send({ firstKey: 41, count: 1, sensors, pendingKey: 41 });
  expect(screen.getByText(/キー 41 未校正/)).toBeVisible();
  expect(screen.getAllByText("1500").length).toBeGreaterThan(0);
  send({ firstKey: 41, count: 1, sensors, filtered: Uint8Array.of(195, 5) });
  expect(screen.getByText("1475")).toBeVisible();
  send({ firstKey: 41, count: 1, sensors, filtered: Uint8Array.of(1) });
  expect(screen.queryByText("1475")).toBeNull();
  send({ firstKey: 41, count: 1, sensors, target: 41, result: -11 });
  expect(screen.getByText(/キー 41 の離鍵値が安定しません/)).toBeVisible();
  send({ firstKey: 41, count: 1, sensors, target: 41, result: -34 });
  expect(screen.getByText(/キー 41 の ADC が測定範囲外/)).toBeVisible();
  send({ firstKey: 41, count: 1, sensors, pendingKey: 41 });
  fireEvent.click(screen.getByText("校正開始"));
  await waitFor(() =>
    expect(requests).toContainEqual({
      $case: "startCalibration",
      value: { firstKey: 41, key: 0, layout: 0 },
    })
  );
  send({ firstKey: 41, count: 1, phase: 3, sensors });
  fireEvent.click(screen.getByText("保存"));
  await waitFor(() =>
    expect(requests).toContainEqual({
      $case: "saveCalibration",
      value: { firstKey: 41, partial: false },
    })
  );
});

it("adds an earlier behavior without pinning the inherited primary", async () => {
  const { requests } = setup();
  await screen.findByText("25%");
  fireEvent.change(screen.getByLabelText("設定対象"), {
    target: { value: "1" },
  });
  fireEvent.click(await screen.findByLabelText("追加動作を有効にする"));
  await screen.findByText("Key Press");
  fireEvent.change(screen.getByLabelText("追加 behavior"), {
    target: { value: "12" },
  });
  fireEvent.change(screen.getByLabelText("追加キー"), {
    target: { value: String(0x70004) },
  });
  fireEvent.change(screen.getByLabelText("追加閾値"), {
    target: { value: "25" },
  });
  expect((screen.getByText("個別に適用") as HTMLButtonElement).disabled).toBe(
    true
  );
  fireEvent.change(screen.getByLabelText("追加閾値"), {
    target: { value: "15" },
  });
  expect(screen.getByText(/浅押しで追加動作、深押しで標準動作/)).toBeVisible();
  fireEvent.click(
    screen.getByLabelText("浅押しと深押しのどちらか一方だけ発動")
  );
  fireEvent.change(screen.getByLabelText("深押しの判定時間"), {
    target: { value: "80" },
  });
  expect(screen.getByText(/標準動作のみ発動/)).toBeVisible();
  expect(screen.queryByText(/両方が有効|標準動作が加わります/)).toBeNull();
  fireEvent.click(screen.getByText("個別に適用"));
  await screen.findByText("設定を反映しました");
  expect(requests.at(-1)).toMatchObject({
    $case: "set",
    value: {
      key: 1,
      primary: 0,
      extra: {
        threshold: 15,
        exclusiveMs: 80,
        behaviorId: 12,
        param1: 0x70004,
        param2: 0,
      },
    },
  });
});

it("selects non-contiguous Hall input IDs and directions from Studio metadata", async () => {
  const { requests } = setup();
  await screen.findByText("25%");
  fireEvent.change(screen.getByLabelText("設定対象"), {
    target: { value: "41" },
  });
  fireEvent.click(await screen.findByLabelText("追加動作を有効にする"));
  await screen.findByText("Hall Move");
  fireEvent.change(screen.getByLabelText("追加 behavior"), {
    target: { value: "19" },
  });
  const target = screen.getByRole("combobox", {
    name: "出力デバイス",
  }) as HTMLSelectElement;
  expect(target.value).toBe("3");
  expect(screen.getByRole("option", { name: "スクロール ←" })).toHaveValue("7");
  expect(target.options[1].text).toBe("Fine");
  fireEvent.change(target, { target: { value: "9" } });
  fireEvent.change(screen.getByRole("combobox", { name: "方向" }), {
    target: { value: "3" },
  });
  fireEvent.click(screen.getByText("個別に適用"));
  await screen.findByText("設定を反映しました");
  expect(requests.at(-1)).toMatchObject({
    $case: "set",
    value: { key: 41, extra: { behaviorId: 19, param1: 9, param2: 3 } },
  });
});

it("shows zero-valued Hall Move metadata and clears stale selection on Studio changes", async () => {
  const { callback } = setup(false, undefined, true, true);
  await screen.findByText("Test layout");
  const sensors = Uint8Array.from([
    0xdc, 5, 232, 3, 184, 11, 0, 0, 25, 0, 0, 0,
  ]);
  act(() =>
    callback("custom")({
      payload: Snapshot.encode(
        Snapshot.create({ firstKey: 1, count: 1, sensors })
      ).finish(),
    })
  );
  const key = screen.getByRole("button", {
    name: "キー 1 Hall Move Hall Pointer +X",
  });
  expect(key).toHaveTextContent("+X");
  expect(key).toHaveTextContent("#0");
  fireEvent.click(key);
  fireEvent.click(await screen.findByLabelText("追加動作を有効にする"));
  await screen.findByText("Hall Move");
  expect(screen.getByText(/一部の behavior/)).toBeVisible();
  const calls = () =>
    (call_rpc as jest.Mock).mock.calls.filter(
      ([, r]) => r.behaviors?.getBehaviorDetails?.behaviorId === 19
    ).length;
  const before = calls();
  act(() => callback("keymap")({ unsavedChangesStatusChanged: false }));
  await waitFor(() =>
    expect(screen.getByLabelText("設定対象")).toHaveValue("0")
  );
  expect(screen.queryByRole("button", { name: /キー 1 Hall Move/ })).toBeNull();
  await screen.findByText("Test layout");
  expect(calls()).toBe(before);
});

it("expires individual ADC records while the other page stays live", async () => {
  const { callback } = setup(false, undefined, true);
  await screen.findByText("Test layout");
  jest.useFakeTimers();
  try {
    fireEvent.click(screen.getByText("生 ADC・校正"));
    const send = (firstKey: number) =>
      act(() =>
        callback("custom")({
          payload: Snapshot.encode(
            Snapshot.create({
              firstKey,
              count: 2,
              phase: 3,
              sensors: Uint8Array.from([
                220, 5, 232, 3, 184, 11, 0, 0, 25, 0, 0, 0,
              ]),
            })
          ).finish(),
        })
      );
    send(1);
    send(2);
    expect(screen.getByText("保存")).toBeEnabled();
    act(() => jest.advanceTimersByTime(1500));
    send(2);
    act(() => jest.advanceTimersByTime(500));
    expect(screen.getByText("保存")).toBeDisabled();
    expect(screen.getByText(/底打ち 1 \/ 2/)).toBeVisible();
  } finally {
    jest.useRealTimers();
  }
});

it("keeps stored and compensated readings separate and waits for the correct half to acknowledge a write", async () => {
  const { requests, callback } = setup(false, undefined, true);
  await screen.findByText("Test layout");
  fireEvent.click(screen.getByText("生 ADC・校正"));
  const send = (firstKey: number, token = 0, bytes = 12) =>
    act(() =>
      callback("custom")({
        payload: Snapshot.encode(
          Snapshot.create({
            firstKey,
            token,
            count: 5,
            minSpan: 64,
            sensors: Uint8Array.from(
              { length: bytes },
              (_, i) => [220, 5, 232, 3, 184, 11, 0, 1, 25, 0, 60, 180][i % 12]
            ),
          })
        ).finish(),
      })
    );
  send(41);
  fireEvent.change(screen.getByLabelText("設定対象"), {
    target: { value: "41" },
  });
  expect(screen.getByText(/保存値 968.*適用中 1000/)).toBeVisible();
  fireEvent.click(screen.getByText("このキーだけ再校正"));
  await waitFor(() =>
    expect(requests).toContainEqual({
      $case: "startCalibration",
      value: { firstKey: 41, key: 41, layout: 0 },
    })
  );
  await waitFor(() => expect(screen.getByText("このキーを保存")).toBeEnabled());
  fireEvent.click(screen.getByText("生 ADC を底打ち値に採用"));
  fireEvent.click(screen.getByText("このキーを保存"));
  const req = requests.find((r) => r.$case === "setCalibration");
  if (!req || req.$case !== "setCalibration") throw Error("missing write");
  expect(req.value.key).toBe(41);
  expect([...req.value.endpoints]).toEqual([60, 93]);
  send(1, req.value.token);
  send(41, req.value.token, 1);
  send(41, req.value.token, 60);
  send(43, req.value.token, 48);
  expect(screen.getByText("保存結果を待っています")).toBeVisible();
  send(41, req.value.token, 48);
  expect(await screen.findByText("校正値を保存しました")).toBeVisible();
});

it("shows per-key release noise, saves only confirmed peaks and guards undo by half, profile and token", async () => {
  const { requests, callback } = setup(false, undefined, true);
  await screen.findByText("Test layout");
  fireEvent.click(screen.getByText("生 ADC・校正"));
  const send = (phase: number, up: number, token = 0, firstKey = 41) =>
    act(() =>
      callback("custom")({
        payload: Snapshot.encode(
          Snapshot.create({
            firstKey,
            token,
            count: 2,
            phase,
            minSpan: 64,
            sensors: Uint8Array.of(
              220,
              5,
              232,
              3,
              184,
              11,
              0,
              1,
              25,
              0,
              up,
              187,
              220,
              5,
              0,
              0,
              0,
              0,
              1,
              0,
              254,
              1,
              0,
              0
            ),
            noise: Uint8Array.of(12, 0, 10, 1),
            status: Uint8Array.of(1, 2),
          })
        ).finish(),
      })
    );
  send(3, 60);
  expect(screen.getByText(/変動が大きすぎます.*266 ADC/)).toBeVisible();
  expect(screen.getByText("保存")).toBeDisabled();
  fireEvent.click(screen.getByText("測定できたキーだけ保存"));
  await waitFor(() =>
    expect(requests).toContainEqual({
      $case: "saveCalibration",
      value: { firstKey: 41, partial: true },
    })
  );
  send(0, 62, 0, 1);
  expect(screen.queryByText(/校正を元に戻す/)).toBeNull();
  send(0, 62);
  await waitFor(() =>
    expect(screen.getByText("子機の校正を元に戻す")).toBeEnabled()
  );
  fireEvent.click(screen.getByText("子機の校正を元に戻す"));
  const edit = () =>
    requests.filter((r) => r.$case === "setCalibration").at(-1)!.value;
  expect(edit().key).toBe(41);
  expect([...edit().endpoints]).toEqual([60, 187]);
  send(0, 60, edit().token, 1);
  expect(screen.queryByText(/校正をやり直す/)).toBeNull();
  send(0, 60, edit().token);
  fireEvent.click(screen.getByText("子機の校正をやり直す"));
  expect([...edit().endpoints]).toEqual([62, 187]);
  send(0, 62, edit().token);
  expect(screen.getByText("子機の校正を元に戻す")).toBeVisible();
  send(0, 63, edit().token);
  expect(screen.queryByText(/校正を元に戻す/)).toBeNull();
});

it("loads once on expansion and validates travel, curve and independent Rapid Trigger overrides", async () => {
  const { requests } = setup();
  await screen.findByText("25%");
  const readCount = () =>
    requests.filter((r) => r.$case === "getTuning").length;
  expect(readCount()).toBe(0);
  fireEvent.click(
    screen.getByRole("button", { name: /入力補正・ラピッドトリガー/ })
  );
  await screen.findByLabelText("ノイズフィルター");
  const change = (label: string, value: string) =>
    fireEvent.change(screen.getByLabelText(label), { target: { value } });
  const apply = screen.getByText("入力補正を反映");
  change("総ストローク（µm）", "600");
  expect(apply).toBeDisabled();
  change("総ストローク（µm）", "4000");
  change("ADC 50% 時", "25");
  expect(apply).toBeDisabled();
  fireEvent.click(screen.getByText("直線に戻す"));
  change("ADC 50% 時", "55");
  change("ノイズフィルター", "3");
  change("離鍵側の無効域", "5");
  change("底打ち側の無効域", "10");
  change("ヒステリシス", "4");
  const rt = "ラピッドトリガーを有効にする";
  fireEvent.click(screen.getByLabelText(rt));
  change("再入力に必要な押し込み量", "8");
  change("解除に必要な戻り量", "11");
  expect(screen.getByText("8% ≈ 0.27 mm")).toBeVisible();
  fireEvent.click(apply);
  await screen.findByText("入力補正を反映しました");
  expect(readCount()).toBe(1);
  expect(requests.at(-1)).toMatchObject({
    $case: "setTuning",
    value: {
      key: 0,
      tuning: {
        filter: 3,
        strokeUm: 4000,
        curve50: 55,
        top: 5,
        bottom: 10,
        hysteresis: 4,
        press: 8,
        release: 11,
      },
    },
  });
  change("設定対象", "41");
  const override = "キー 41 だけ上書きする";
  await screen.findByLabelText(override);
  expect(screen.getByLabelText(rt)).toBeChecked();
  expect(screen.getByLabelText(rt)).toBeDisabled();
  fireEvent.click(screen.getByLabelText(override));
  fireEvent.click(screen.getByLabelText(rt));
  const save = screen.getByText("ラピッドトリガーを反映");
  fireEvent.click(save);
  await screen.findByText("キー 41 のラピッドトリガーを設定しました");
  const lastSet = () => requests.filter((r) => r.$case === "setTuning").at(-1);
  expect(lastSet()).toMatchObject({
    value: { key: 41, tuning: { press: 0, release: 0 } },
  });
  fireEvent.click(screen.getByLabelText(override));
  fireEvent.click(save);
  await screen.findByText("キー 41 のラピッドトリガーを共通設定に戻しました");
  expect(lastSet()).toMatchObject({ value: { key: 41, tuning: undefined } });
  expect(screen.getByLabelText(rt)).toBeChecked();
  expect(readCount()).toBe(2);
});
