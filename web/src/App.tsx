import { useCallback, useContext, useEffect, useState } from "react";
import "./App.css";
import { usbConnector } from "./usb";
import { call_rpc } from "@zmkfirmware/zmk-studio-ts-client";
import type { Extra } from "./proto/cormoran/hall/hall";
import { Keyboard } from "./Keyboard";
import { TuningPanel } from "./TuningPanel";
import { legend } from "./legend";
import { readBehavior, type BehaviorOption } from "./behaviors";
import { connect as gattConnect } from "@zmkfirmware/zmk-studio-ts-client/transport/gatt";
import {
  ZMKConnection,
  ZMKAppContext,
  useStudioLockState,
  isWebBluetoothSupported,
  useCustomSubsystem,
  connectSerial,
} from "@cormoran/zmk-studio-react-hook";
import {
  Polarity,
  Thresholds,
  Request,
  Response,
  Snapshot,
} from "./proto/cormoran/hall/hall";

type Command = NonNullable<Request["requestType"]>;
import { type Call, invoke, describe } from "./rpc";
const codec = {
  encode: (requestType: Command) => Request.encode({ requestType }).finish(),
  decode: (bytes: Uint8Array) => Response.decode(bytes),
};

async function thresholds(
  call: Call,
  command: Extract<Command, { $case: "get" | "set" | "clear" }>
) {
  const reply = await invoke(call, command);
  if (!("thresholds" in reply.value) || !reply.value.thresholds)
    throw new Error("応答に設定値がありません。");
  return reply.value.thresholds;
}

async function stream(
  call: Call,
  enabled: boolean,
  floor: number,
  intervalMs: number
) {
  const reply = await invoke(call, {
    $case: "stream",
    value: { enabled, floor, intervalMs },
  });
  if (
    reply.$case !== "stream" ||
    reply.value.enabled !== enabled ||
    reply.value.floor !== floor ||
    reply.value.intervalMs !== intervalMs
  )
    throw new Error("通知設定が一致しません。");
}

export default function App() {
  const usb = usbConnector();
  return (
    <main>
      <header>
        <b>
          <span aria-hidden="true">⌁</span> HALL SCAN
        </b>
        <a
          href="https://github.com/cormoran/zmk-driver-hall-scan#readme"
          target="_blank"
          rel="noreferrer"
        >
          使い方 ↗
        </a>
      </header>
      <h1>磁気スイッチ設定</h1>
      <ZMKConnection
        autoReconnect={usb === connectSerial}
        renderDisconnected={({ connect, isLoading, error }) => (
          <section className="connect">
            <div>
              <h2>キーボードを接続</h2>
              <p>
                標準動作と追加動作の閾値を調整したり、キーの押し込み量をリアルタイムで確認したりできます。
              </p>
              {error && <p role="alert">{error}</p>}
              {isLoading ? (
                <p>接続中…</p>
              ) : (
                <>
                  <div className="actions">
                    {usb && (
                      <button onClick={() => connect(usb)}>USB で接続</button>
                    )}
                    {isWebBluetoothSupported() && (
                      <button
                        className="secondary"
                        onClick={() => connect(gattConnect)}
                      >
                        Bluetooth で接続
                      </button>
                    )}
                  </div>
                  {!usb && !isWebBluetoothSupported() ? (
                    <p role="alert">
                      HTTPS または localhost で Chrome、Edge
                      などの対応ブラウザーを使ってください。
                    </p>
                  ) : (
                    <p className="note">
                      機器が見つからない場合は、キーボードの{" "}
                      <code>&amp;studio_unlock</code>{" "}
                      キーでロックを解除してください。
                    </p>
                  )}
                </>
              )}
            </div>
            <svg viewBox="0 0 240 230" aria-hidden="true">
              <g
                stroke="currentColor"
                strokeWidth="2"
                strokeLinejoin="round"
                fill="none"
              >
                <path d="M38 166l82-34 82 34v12l-82 34-82-34z" fill="#dcebe7" />
                <path d="M38 166l82 34 82-34m-82 34v12" />
                <path d="M90 84h60v66l-30 12-30-12z" fill="#fff" />
                <path d="M90 116l30 12 30-12m-30 12v34" />
                <path
                  d="M37 70l15-28 68-25 68 25 15 28v17l-83 33-83-33z"
                  fill="#b6f0dd"
                />
                <path d="M37 70l83 33 83-33m-83 33v17M52 42l68 26 68-26" />
                <path
                  d="M12 106h72m72 0h72M12 144h72m72 0h72"
                  strokeDasharray="4 5"
                  stroke="#198876"
                />
              </g>
            </svg>
          </section>
        )}
        renderConnected={({ disconnect, deviceName }) => (
          <>
            <div className="device">
              <strong>{deviceName}</strong>
              <button className="secondary" onClick={disconnect}>
                切断
              </button>
            </div>
            <Panel />
          </>
        )}
      />
    </main>
  );
}

export function Panel() {
  const { call, subsystem, ready } = useCustomSubsystem(
    "cormoran__hall",
    codec
  );
  const { lockState } = useStudioLockState();
  if (!ready || !subsystem)
    return (
      <section role="alert">
        磁気スイッチの設定機能が見つかりません。ファームウェアの設定を確認してください。
      </section>
    );
  if (lockState === "locked")
    return (
      <section>
        キーボードの <code>&amp;studio_unlock</code> キーで Studio
        のロックを解除してください。
      </section>
    );
  if (lockState === "unknown")
    return <section>Studio のロック状態を確認中…</section>;
  return <ActivePanel call={call} index={subsystem.index} />;
}

function ActivePanel({ call, index }: { call: Call; index: number }) {
  const [keyId, select] = useState(0);
  const [halves, update] = useState<Record<number, Uint8Array>>({});
  const resetSelection = useCallback(() => {
    select(0);
    update({});
  }, []);
  return (
    <>
      <Keyboard
        resetSelection={resetSelection}
        call={call}
        index={index}
        selected={keyId}
        select={select}
        halves={halves}
      />
      <TuningPanel keyId={keyId} call={call} />
      <div className="grid">
        <section>
          <h2>作動点</h2>
          <label>
            設定対象
            <select
              value={keyId}
              onChange={(e) => select(Number(e.target.value))}
            >
              <option value={0}>全キー共通</option>
              {[0, 40].map((offset) => (
                <optgroup key={offset} label={offset ? "子機" : "親機"}>
                  {Array.from({ length: 40 }, (_, i) => offset + i + 1).map(
                    (id) => (
                      <option key={id} value={id}>
                        キー {id}
                      </option>
                    )
                  )}
                </optgroup>
              ))}
            </select>
          </label>
          <Editor key={keyId} keyId={keyId} call={call} />
        </section>
        <Monitor
          call={call}
          index={index}
          select={select}
          halves={halves}
          update={update}
        />
      </div>
    </>
  );
}

const directions = {
  [Polarity.DEFAULT]: "自動（校正値に従う）",
  [Polarity.AUTOMATIC]: "自動（校正値に従う）",
  [Polarity.INCREASING]: "押すと ADC が増える",
  [Polarity.DECREASING]: "押すと ADC が減る",
  [Polarity.UNRECOGNIZED]: "不明",
};

function Editor({ keyId, call }: { keyId: number; call: Call }) {
  const [data, setData] = useState<Thresholds>();
  const [busy, setBusy] = useState(true);
  const [message, setMessage] = useState("");
  const [error, setError] = useState("");
  const [attempt, retry] = useState(0);
  useEffect(() => {
    let active = true;
    async function read() {
      // A StrictMode remount can invalidate this load before any I/O.
      await Promise.resolve();
      if (!active) return;
      try {
        const response = await thresholds(call, {
          $case: "get",
          value: { key: keyId },
        });
        if (active) setData(response);
      } catch (e) {
        if (active) setError(describe(e));
      } finally {
        if (active) setBusy(false);
      }
    }
    void read();
    return () => {
      active = false;
    };
  }, [keyId, call, attempt]);
  async function apply(op: "set" | "clear") {
    if (!data) return;
    setBusy(true);
    setError("");
    setMessage("");
    try {
      const response = await thresholds(
        call,
        op === "clear"
          ? { $case: op, value: { key: keyId } }
          : {
              $case: op,
              value: {
                key: keyId,
                primary: keyId && !data.primaryOverridden ? 0 : data.primary,
                polarity: data.polarity,
                extra: data.extra,
              },
            }
      );
      setData(response);
      setMessage(
        op === "clear" ? "共通設定に戻しました" : "設定を反映しました"
      );
    } catch (e) {
      setError(describe(e));
    } finally {
      setBusy(false);
    }
  }
  return (
    <>
      {error && <p role="alert">{error}</p>}
      {!data ? (
        busy ? (
          <p>読み込み中…</p>
        ) : (
          <button
            onClick={() => {
              setBusy(true);
              setError("");
              retry(attempt + 1);
            }}
          >
            再試行
          </button>
        )
      ) : (
        <>
          <p className="note">
            {keyId === 0
              ? "個別設定のないキーに適用"
              : data.overridden
                ? "個別設定を使用中"
                : "共通設定を使用中"}
          </p>
          {keyId !== 0 && (
            <label>
              <input
                type="checkbox"
                disabled={busy}
                checked={data.primaryOverridden}
                onChange={(e) => {
                  setMessage("");
                  setData({
                    ...data,
                    primaryOverridden: e.target.checked,
                    primary: data.globalPrimary,
                  });
                }}
              />
              標準閾値を上書き
            </label>
          )}
          <label>
            磁気スイッチの極性
            <select
              aria-label="磁気スイッチの極性"
              value={
                !keyId && data.polarity === Polarity.AUTOMATIC
                  ? Polarity.DEFAULT
                  : data.polarity
              }
              disabled={busy}
              onChange={(e) => {
                setMessage("");
                setData({
                  ...data,
                  polarity: Number(e.target.value) as Polarity,
                });
              }}
            >
              {keyId !== 0 && (
                <option value={Polarity.DEFAULT}>
                  共通設定を使用（{directions[data.globalPolarity]}）
                </option>
              )}
              <option value={keyId ? Polarity.AUTOMATIC : Polarity.DEFAULT}>
                {directions[Polarity.AUTOMATIC]}
              </option>
              <option value={Polarity.INCREASING}>
                {directions[Polarity.INCREASING]}
              </option>
              <option value={Polarity.DECREASING}>
                {directions[Polarity.DECREASING]}
              </option>
            </select>
          </label>
          <p className="note">
            「生
            ADC・校正」で押したときの値の変化を確認できます。極性を変更したら再校正をおすすめします。
          </p>
          <label>
            標準閾値<strong>{data.primary}%</strong>
            <input
              aria-label="標準閾値"
              type="range"
              min={3}
              max={100}
              value={data.primary}
              disabled={busy || (!!keyId && !data.primaryOverridden)}
              onChange={(e) => {
                setMessage("");
                setData({ ...data, primary: Number(e.target.value) });
              }}
            />
          </label>
          {!!keyId && (
            <>
              <label>
                <input
                  type="checkbox"
                  disabled={busy}
                  checked={!!data.extra}
                  onChange={(e) => {
                    setMessage("");
                    setData({
                      ...data,
                      extra: e.target.checked
                        ? {
                            threshold: data.primary === 75 ? 20 : 75,
                            behaviorId: -1,
                            param1: 0,
                            param2: 0,
                            exclusiveMs: 0,
                          }
                        : undefined,
                    });
                  }}
                />
                追加動作を有効にする
              </label>
              {data.extra && (
                <ExtraEditor
                  busy={busy}
                  extra={data.extra}
                  primary={data.primary}
                  change={(extra) => {
                    setMessage("");
                    setData({ ...data, extra });
                  }}
                />
              )}
            </>
          )}
          <p className="note">
            0% は離した状態、100%
            は底まで押した状態です。両方の閾値を超えると両方が有効です。
          </p>
          <div className="actions">
            <button
              disabled={
                busy ||
                data.extra?.threshold === data.primary ||
                (data.extra && data.extra.behaviorId < 0) ||
                (!!keyId &&
                  !data.primaryOverridden &&
                  !data.polarity &&
                  !data.extra &&
                  !data.overridden)
              }
              onClick={() =>
                apply(
                  keyId &&
                    !data.primaryOverridden &&
                    !data.extra &&
                    !data.polarity
                    ? "clear"
                    : "set"
                )
              }
            >
              {keyId ? "個別に適用" : "全体に適用"}
            </button>
            {keyId !== 0 && (
              <button
                className="secondary"
                disabled={busy || !data.overridden}
                onClick={() => apply("clear")}
              >
                共通設定に戻す
              </button>
            )}
          </div>
          {!data.persistent && (
            <p className="note">設定は電源を切るとリセットされます。</p>
          )}
          <p role="status">{message}</p>
        </>
      )}
    </>
  );
}
function Monitor({
  call,
  index,
  select,
  halves,
  update,
}: {
  call: Call;
  index: number;
  halves: Record<number, Uint8Array>;
  update: React.Dispatch<React.SetStateAction<Record<number, Uint8Array>>>;
  select: (id: number) => void;
}) {
  const subscribe = useContext(ZMKAppContext)?.onNotification;
  const [intervalMs, setIntervalMs] = useState(50);
  const [contacts, setContacts] = useState<Record<number, Uint8Array>>({});
  const [floor, setFloor] = useState(5);
  const [active, setActive] = useState(false);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState("");

  useEffect(() => {
    if (!active || !subscribe || busy) return;
    let cancelled = false;
    // Expire stale readings if the final release notification is lost.
    const stale = new Map<number, number>();
    const unsubscribe = subscribe({
      type: "custom",
      subsystemIndex: index,
      callback: ({ payload }) => {
        if (cancelled) return;
        try {
          const {
            firstKey,
            levels,
            sensors,
            contacts: bits,
          } = Snapshot.decode(payload);
          if (sensors.length) return;
          if ((firstKey !== 1 && firstKey !== 41) || levels.length > 40) return;
          setContacts((old) => ({ ...old, [firstKey]: bits }));
          update((old) => ({ ...old, [firstKey]: levels }));
          window.clearTimeout(stale.get(firstKey));
          stale.set(
            firstKey,
            window.setTimeout(
              () => {
                if (!cancelled)
                  update((old) => ({ ...old, [firstKey]: new Uint8Array() }));
              },
              Math.max(500, 4 * intervalMs)
            )
          );
        } catch {
          setError("通知データを読み取れませんでした。");
        }
      },
    });
    // Firmware ends the stream after 10 seconds without a renewal.
    const timer = window.setInterval(async () => {
      try {
        await stream(call, true, floor, intervalMs);
      } catch (e) {
        if (!cancelled) {
          setActive(false);
          update({});
          setError(describe(e));
        }
      }
    }, 4000);
    return () => {
      cancelled = true;
      unsubscribe();
      stale.forEach((id) => window.clearTimeout(id));
      window.clearInterval(timer);
    };
  }, [subscribe, index, call, active, floor, intervalMs, busy, update]);

  async function toggle() {
    setBusy(true);
    setError("");
    try {
      await stream(call, !active, floor, intervalMs);
      update({});
      setActive(!active);
    } catch (e) {
      setError(describe(e));
      setActive(false);
      update({});
    } finally {
      setBusy(false);
    }
  }
  return (
    <section>
      <h2>入力モニター</h2>
      <label>
        通知間隔
        <select
          aria-label="通知間隔"
          value={intervalMs}
          disabled={active || busy}
          onChange={(e) => setIntervalMs(Number(e.target.value))}
        >
          {[25, 50, 100, 250].map((n) => (
            <option key={n} value={n}>
              {n} ms
            </option>
          ))}
        </select>
      </label>
      {intervalMs < 50 && (
        <p className="note">子機の測定値は最短 50 ms 間隔で更新します。</p>
      )}
      <label>
        通知する押し込み量<strong>{floor}% 以上</strong>
        <input
          type="range"
          aria-label="通知する押し込み量"
          min="0"
          max="100"
          value={floor}
          disabled={active || busy}
          onChange={(e) => setFloor(Number(e.target.value))}
        />
      </label>
      <div className="actions">
        <button onClick={toggle} disabled={busy}>
          {active ? "通知を停止" : "通知を開始"}
        </button>
        {active && <span className="live">受信中</span>}
      </div>
      {error && <p role="alert">{error}</p>}
      <p className="note">
        キーを押すと現在値を表示します。バーを選ぶと、そのキーの作動点を調整できます。
      </p>
      {!active ? (
        <div className="empty">通知はオフです</div>
      ) : (
        <>
          <div className="levels">
            {Object.entries(halves).flatMap(([start, values]) =>
              Array.from(values, (value, i) => {
                const id = Number(start) + i;
                if (value === 255) return null;
                const packed = contacts[Number(start)]?.[i >> 2];
                const state =
                  packed === undefined
                    ? undefined
                    : (packed >> (2 * (i % 4))) & 3;
                return (
                  <button key={id} className="level" onClick={() => select(id)}>
                    キー {id}
                    {value > 100 ? (
                      <span role="alert">校正・配線を確認</span>
                    ) : (
                      <>
                        <meter min={0} max={100} value={value} />
                        <b>{value}%</b>
                        {state !== undefined && (
                          <small>
                            {["未発動", "標準", "追加", "標準＋追加"][state]}
                          </small>
                        )}
                      </>
                    )}
                  </button>
                );
              })
            )}
          </div>
          <div className="empty">入力を待っています</div>
        </>
      )}
    </section>
  );
}

function ExtraEditor({
  extra,
  primary,
  change,
  busy,
}: {
  extra: Extra;
  primary: number;
  change: (value: Extra) => void;
  busy: boolean;
}) {
  const connection = useContext(ZMKAppContext)?.state.connection;
  const [options, setOptions] = useState<BehaviorOption[]>([]);
  const [partial, setPartial] = useState(false);
  const [failed, setFailed] = useState(false);
  useEffect(() => {
    if (!connection) return;
    let live = true;
    async function load() {
      const ids =
        (await call_rpc(connection!, { behaviors: { listAllBehaviors: true } }))
          .behaviors?.listAllBehaviors?.behaviors ?? [];
      if (!ids.length) throw new Error();
      for (const id of ids) {
        if (!live) return;
        const option = await readBehavior(connection!, id);
        if (!live) return;
        if (option) setOptions((old) => [...old, option]);
        else setPartial(true);
      }
    }
    void load().catch(() => {
      if (live) setFailed(true);
    });
    return () => {
      live = false;
    };
  }, [connection]);
  const current = options.find((o) => o.id === extra.behaviorId);
  const codes = [
    ...Array.from({ length: 79 }, (_, i) => i + 4),
    ...Array.from({ length: 8 }, (_, i) => 224 + i),
  ].map((n) => 0x70000 + n);
  return (
    <>
      <label>
        追加閾値<strong>{extra.threshold}%</strong>
        <input
          type="range"
          min={3}
          max={100}
          aria-label="追加閾値"
          value={extra.threshold}
          disabled={busy}
          onChange={(e) =>
            change({ ...extra, threshold: Number(e.target.value) })
          }
        />
      </label>
      <label>
        <input
          type="checkbox"
          checked={!!extra.exclusiveMs}
          disabled={busy}
          onChange={(e) =>
            change({ ...extra, exclusiveMs: e.target.checked ? 60 : 0 })
          }
        />
        浅押しと深押しのどちらか一方だけ発動
      </label>
      {!!extra.exclusiveMs && (
        <label>
          深押しの判定時間<strong>{extra.exclusiveMs} ms</strong>
          <input
            type="range"
            aria-label="深押しの判定時間"
            min={1}
            max={250}
            value={extra.exclusiveMs}
            disabled={busy}
            onChange={(e) =>
              change({ ...extra, exclusiveMs: Number(e.target.value) })
            }
          />
        </label>
      )}
      <p className="note">
        {extra.threshold === primary
          ? "標準と異なる値にしてください。"
          : extra.exclusiveMs
            ? `判定時間内に深く押すと${extra.threshold < primary ? "標準" : "追加"}動作のみ発動します。浅押しは時間切れか離鍵時に確定します。`
            : extra.threshold < primary
              ? "浅押しで追加動作、深押しで標準動作が加わります。"
              : "浅押しで標準動作、深押しで追加動作が加わります。"}
      </p>
      <label>
        追加 behavior（全レイヤー共通）
        <select
          aria-label="追加 behavior"
          value={extra.behaviorId}
          disabled={busy}
          onChange={(e) => {
            const behaviorId = Number(e.target.value);
            const option = options.find((o) => o.id === behaviorId);
            change({
              ...extra,
              behaviorId,
              param1: option?.param1[0]?.value ?? 0,
              param2: option?.param2[0]?.value ?? 0,
            });
          }}
        >
          <option value={-1}>選択してください</option>
          {!current && extra.behaviorId >= 0 && (
            <option value={extra.behaviorId}>#{extra.behaviorId}</option>
          )}
          {options.map((o) => (
            <option key={o.id} value={o.id}>
              {o.name}
            </option>
          ))}
        </select>
      </label>
      {partial && (
        <p className="note">
          一部の behavior
          を取得できませんでした。追加動作を開き直すと再試行します。
        </p>
      )}
      {failed && (
        <p role="alert">
          behavior 一覧を取得できませんでした。再接続してください。
        </p>
      )}
      {current?.keyboard && (
        <label>
          キー
          <select
            aria-label="追加キー"
            value={codes.includes(extra.param1) ? extra.param1 : 0}
            disabled={busy}
            onChange={(e) =>
              change({ ...extra, param1: Number(e.target.value) })
            }
          >
            <option value={0}>キーコードを指定</option>
            {codes.map((param1) => (
              <option key={param1} value={param1}>
                {legend({ ...extra, param1 })} ({param1 & 65535})
              </option>
            ))}
          </select>
        </label>
      )}
      {(["param1", "param2"] as const).map((field, i) =>
        current?.[field].length ? (
          <label key={field}>
            {current.name === "Hall Move"
              ? i
                ? "方向"
                : "出力デバイス"
              : "引数 " + (i + 1)}
            <select
              disabled={busy}
              value={extra[field]}
              onChange={(e) =>
                change({ ...extra, [field]: Number(e.target.value) })
              }
            >
              {!current[field].some((c) => c.value === extra[field]) && (
                <option disabled value={extra[field]}>
                  #{extra[field]}
                </option>
              )}
              {current[field].map((c) => (
                <option key={c.value} value={c.value}>
                  {c.label}
                </option>
              ))}
            </select>
          </label>
        ) : (
          <label key={field}>
            引数 {i + 1}（未使用は 0）
            <input
              type="number"
              min={0}
              max={4294967295}
              disabled={busy}
              value={extra[field]}
              onChange={(e) => {
                const n = Number(e.target.value);
                if (Number.isInteger(n) && n >= 0 && n <= 4294967295)
                  change({ ...extra, [field]: n });
              }}
            />
          </label>
        )
      )}
    </>
  );
}
