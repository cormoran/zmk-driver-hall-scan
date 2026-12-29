import { useContext, useEffect, useState } from "react";
import "./App.css";
import { Keyboard } from "./Keyboard";
import { connect as gattConnect } from "@zmkfirmware/zmk-studio-ts-client/transport/gatt";
import {
  ZMKConnection,
  ZMKAppContext,
  useStudioLockState,
  isWebSerialSupported,
  isWebBluetoothSupported,
  useCustomSubsystem,
  connectSerial,
} from "@cormoran/zmk-studio-react-hook";
import {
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

async function stream(call: Call, enabled: boolean, floor: number) {
  const reply = await invoke(call, {
    $case: "stream",
    value: { enabled, floor },
  });
  if (
    reply.$case !== "stream" ||
    reply.value.enabled !== enabled ||
    reply.value.floor !== floor
  )
    throw new Error("通知設定が一致しません。");
}

export default function App() {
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
        autoReconnect
        renderDisconnected={({ connect, isLoading, error }) => (
          <section className="connect">
            <div>
              <h2>キーボードを接続</h2>
              <p>
                浅押しと深押しの閾値を調整したり、キーの押し込み量をリアルタイムで確認したりできます。
              </p>
              {error && <p role="alert">{error}</p>}
              {isLoading ? (
                <p>接続中…</p>
              ) : (
                <>
                  <div className="actions">
                    {isWebSerialSupported() && (
                      <button onClick={() => connect(connectSerial)}>
                        USB で接続
                      </button>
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
                  {!isWebSerialSupported() && !isWebBluetoothSupported() ? (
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
  const [keyId, select] = useState(0);
  const [halves, update] = useState<Record<number, Uint8Array>>({});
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
  return (
    <>
      <Keyboard
        call={call}
        index={subsystem.index}
        selected={keyId}
        select={select}
        halves={halves}
      />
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
          index={subsystem.index}
          select={select}
          halves={halves}
          update={update}
        />
      </div>
    </>
  );
}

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
              value: { key: keyId, shallow: data.shallow, deep: data.deep },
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
          {(["shallow", "deep"] as const).map((stage) => {
            const shallow = stage === "shallow";
            return (
              <label key={stage}>
                {shallow ? "浅押し" : "深押し"}
                <strong>{data[stage]}%</strong>
                <input
                  type="range"
                  disabled={busy}
                  aria-label={shallow ? "浅押し" : "深押し"}
                  value={data[stage]}
                  min={shallow ? 3 : data.shallow + 1}
                  max={shallow ? data.deep - 1 : 100}
                  onChange={(e) => {
                    setData({ ...data, [stage]: Number(e.target.value) });
                    setMessage("");
                  }}
                />
              </label>
            );
          })}
          <p className="note">
            0% は離した状態、100%
            は底まで押した状態です。深押し中も浅押しは有効です。
          </p>
          <div className="actions">
            <button disabled={busy} onClick={() => apply("set")}>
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
          const { firstKey, levels, sensors } = Snapshot.decode(payload);
          if (sensors.length) return;
          if ((firstKey !== 1 && firstKey !== 41) || levels.length > 40) return;
          update((old) => ({ ...old, [firstKey]: levels }));
          window.clearTimeout(stale.get(firstKey));
          stale.set(
            firstKey,
            window.setTimeout(() => {
              if (!cancelled)
                update((old) => ({ ...old, [firstKey]: new Uint8Array() }));
            }, 500)
          );
        } catch {
          setError("通知データを読み取れませんでした。");
        }
      },
    });
    // Firmware ends the stream after 10 seconds without a renewal.
    const timer = window.setInterval(async () => {
      try {
        await stream(call, true, floor);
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
  }, [subscribe, index, call, active, floor, busy, update]);

  async function toggle() {
    setBusy(true);
    setError("");
    try {
      await stream(call, !active, floor);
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
                return (
                  <button key={id} className="level" onClick={() => select(id)}>
                    キー {id}
                    {value > 100 ? (
                      <span role="alert">校正・配線を確認</span>
                    ) : (
                      <>
                        <meter min={0} max={100} value={value} />
                        <b>{value}%</b>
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
