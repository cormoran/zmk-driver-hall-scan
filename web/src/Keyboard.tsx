import { useContext, useEffect, useState } from "react";
import { ZMKAppContext } from "@cormoran/zmk-studio-react-hook";
import {
  call_rpc,
  type RpcConnection,
} from "@zmkfirmware/zmk-studio-ts-client";
import type { BehaviorBinding } from "@zmkfirmware/zmk-studio-ts-client/keymap";
import { Snapshot } from "./proto/cormoran/hall/hall";
import { type Call, invoke, describe } from "./rpc";

type Sensor = {
  raw: number;
  up: number;
  down: number;
  shallow: number;
  deep: number;
  level: number;
  fault: boolean;
};
type Half = {
  count: number;
  phase: number;
  saved: boolean;
  result: number;
  layout: number;
  keys: Record<number, Sensor>;
  time: number;
};
type Halves = Record<number, Half>;
const base = (id: number) => (id > 40 ? 41 : 1);

function mergePage(old: Halves, page: Snapshot): Halves {
  const { firstKey, count, phase, sensors, layout, result, saved } = page;
  const first = base(firstKey);
  if (
    !sensors.length ||
    sensors.length % 10 ||
    sensors.length > 80 ||
    firstKey < 1 ||
    count > 40 ||
    firstKey + sensors.length / 10 > first + count
  )
    return old;
  const prior = old[first];
  const keys =
    prior?.phase === phase && prior.layout === layout && prior.count === count
      ? { ...prior.keys }
      : {};
  const view = new DataView(sensors.buffer, sensors.byteOffset, sensors.length);
  for (let i = 0; i < sensors.length; i += 10) {
    keys[firstKey + i / 10] = {
      raw: view.getUint16(i, true),
      up: view.getUint16(i + 2, true),
      down: view.getUint16(i + 4, true),
      shallow: sensors[i + 6],
      deep: sensors[i + 7],
      level: sensors[i + 8],
      fault: !!sensors[i + 9],
    };
  }
  return {
    ...old,
    [first]: { keys, count, phase, result, layout, saved, time: Date.now() },
  };
}

function legend(
  binding: BehaviorBinding | undefined,
  names: Map<number, string>
) {
  if (!binding) return "–";
  const { behaviorId, param1, param2 } = binding;
  const code = param1 & 65535;
  if (param1 >>> 16 === 7) {
    if (code >= 4 && code <= 29) return String.fromCharCode(code + 61);
    if (code >= 30 && code <= 39) return String((code - 29) % 10);
    const common: Record<number, string> = {
      40: "Enter",
      41: "Esc",
      42: "⌫",
      43: "Tab",
      44: "Space",
      45: "-",
      46: "=",
      47: "[",
      48: "]",
      49: "\\",
      50: "#",
      51: ";",
      52: "'",
      53: "`",
      54: ",",
      55: ".",
      56: "/",
      57: "Caps",
      73: "Ins",
      74: "Home",
      75: "PgUp",
      76: "Del",
      77: "End",
      78: "PgDn",
      79: "→",
      80: "←",
      81: "↓",
      82: "↑",
      135: "ろ",
      136: "かな",
      137: "¥",
      138: "変換",
      139: "無変換",
      224: "Ctrl",
      225: "Shift",
      226: "Alt",
      227: "GUI",
      228: "Ctrl",
      229: "Shift",
      230: "Alt",
      231: "GUI",
    };
    if (common[code]) return common[code];
    if (code >= 58 && code <= 69) return "F" + (code - 57);
  }
  const name = names.get(behaviorId) ?? "#" + behaviorId;
  if (name === "None") return "–";
  if (name === "Studio Unlock") return "Unlock";
  return [
    name,
    ...(param1 || param2 ? [param1] : []),
    ...(param2 ? [param2] : []),
  ].join(" ");
}

async function readLayout(connection: RpcConnection, alive: () => boolean) {
  const info = (
    await call_rpc(connection, { keymap: { getPhysicalLayouts: true } })
  ).keymap?.getPhysicalLayouts;
  const layout = info?.layouts[info.activeLayoutIndex];
  if (!layout || !info || !alive())
    throw new Error("配列を取得できませんでした。");
  const layers = (await call_rpc(connection, { keymap: { getKeymap: true } }))
    .keymap?.getKeymap?.layers;
  if (!layers?.length) throw new Error("キーマップを取得できませんでした。");
  const names = new Map<number, string>();
  for (const behaviorId of new Set(
    layers.flatMap((l) => l.bindings.map((b) => b.behaviorId))
  )) {
    if (!alive()) break;
    try {
      const detail = (
        await call_rpc(connection, {
          behaviors: { getBehaviorDetails: { behaviorId } },
        })
      ).behaviors?.getBehaviorDetails;
      if (detail) names.set(behaviorId, detail.displayName);
    } catch {
      /* Behavior IDs remain usable on firmware without metadata. */
    }
  }
  return { layout, layers, names, index: info.activeLayoutIndex };
}

type Props = {
  call: Call;
  index: number;
  selected: number;
  select: (id: number) => void;
  halves: Record<number, Uint8Array>;
};
export function Keyboard({ call, index, selected, select, halves }: Props) {
  const app = useContext(ZMKAppContext);
  const connection = app?.state.connection;
  const subscribe = app?.onNotification;
  const [data, setData] = useState<Awaited<ReturnType<typeof readLayout>>>();
  const [layer, setLayer] = useState(0);
  const [adc, setAdc] = useState(false);
  const [sides, setSides] = useState<Halves>({});
  const [error, setError] = useState("");
  const [attempt, reload] = useState(0);
  const [busy, setBusy] = useState(false);
  const [clock, tick] = useState(0);
  useEffect(() => {
    if (!connection) return;
    let live = true;
    void Promise.resolve().then(async () => {
      if (!live) return;
      try {
        const next = await readLayout(connection, () => live);
        if (live) {
          setData(next);
          setLayer(0);
        }
      } catch {
        if (live)
          setError(
            "配列を取得できません。キー番号での設定は引き続き使えます。"
          );
      }
    });
    return () => {
      live = false;
    };
  }, [connection, attempt]);

  useEffect(() => {
    if (!subscribe || (!data && !adc)) return;
    let live = true;
    const unsubscribe = subscribe({
      type: "custom",
      subsystemIndex: index,
      callback: ({ payload }) => {
        if (!live) return;
        try {
          const page = Snapshot.decode(payload);
          if (page.sensors.length) setSides((old) => mergePage(old, page));
        } catch {
          setError("ADC データを読み取れませんでした。");
        }
      },
    });
    const watch = async (enabled: boolean) => {
      try {
        await invoke(call, {
          $case: "diagnostics",
          value: { enabled, positionsOnly: !adc },
        });
      } catch (e) {
        if (live) setError(describe(e));
      }
    };
    void watch(true);
    // Discover the transform once. Only the ADC view keeps the lease alive.
    const timer = adc
      ? window.setInterval(() => void watch(true), 4000)
      : window.setTimeout(() => void watch(false), 2500);
    const check = adc
      ? window.setInterval(() => tick(Date.now()), 500)
      : undefined;
    return () => {
      live = false;
      unsubscribe();
      window.clearInterval(timer);
      window.clearInterval(check);
    };
  }, [subscribe, index, call, data, adc]);
  async function command(
    firstKey: number,
    op: "startCalibration" | "saveCalibration" | "cancelCalibration"
  ) {
    setBusy(true);
    setError("");
    try {
      await invoke(call, { $case: op, value: { firstKey } });
    } catch (e) {
      setError(describe(e));
    } finally {
      setBusy(false);
    }
  }
  const keys = Object.entries(sides)
    .flatMap(([first, s]) =>
      s.layout === data?.index
        ? Object.entries(s.keys).map(([id, k]) => ({
            id: +id,
            k,
            side: +first,
            attrs: data?.layout.keys[k.shallow],
          }))
        : []
    )
    .filter((item) => item.attrs && item.attrs.width > 0);
  const chosen = sides[base(selected)];
  const sensor = chosen?.keys[selected];
  const active =
    adc &&
    Object.values(sides).some((s) => s.phase >= 2 && clock - s.time < 1800);
  const bounds = keys.map(({ attrs: a }) => a!);
  const left = Math.min(...bounds.map((a) => a.x), 0) - 25,
    top = Math.min(...bounds.map((a) => a.y), 0) - 25;
  const width = Math.max(...bounds.map((a) => a.x + a.width), 1) - left + 25;
  const height = Math.max(...bounds.map((a) => a.y + a.height), 1) - top + 25;
  const bindings = data?.layers[layer]?.bindings;
  return (
    <section className="keyboard">
      <div className="actions">
        <h2>{data?.layout.name || "キー配列"}</h2>
        {data && (
          <select
            aria-label="レイヤー"
            value={layer}
            onChange={(e) => setLayer(+e.target.value)}
          >
            {data.layers.map((l, i) => (
              <option key={l.id} value={i}>
                {l.name || "Layer " + i}
              </option>
            ))}
          </select>
        )}
        <button
          className="secondary"
          onClick={() => {
            setError("");
            setSides({});
            setData(undefined);
            reload(attempt + 1);
          }}
          disabled={active}
        >
          配列を再取得
        </button>
        <button className="secondary" onClick={() => select(0)}>
          全キー共通に戻る
        </button>
        <button
          disabled={active}
          onClick={() => {
            tick(Date.now());
            setAdc(!adc);
          }}
        >
          {adc ? "ADC 表示を終了" : "生 ADC・校正"}
        </button>
      </div>
      {error && <p className="note">{error}</p>}
      {keys.length > 0 ? (
        <div className="board">
          <svg
            viewBox={[left, top, width, height].join(" ")}
            aria-label="磁気スイッチ配列"
          >
            {keys.map(({ id, k, side, attrs }) => {
              const { x, y, width: w, height: h, r, rx, ry } = attrs!;
              const s = sides[side];
              const fresh = adc && k.level !== 255 && clock - s.time < 1800;
              const value =
                fresh && s.phase === 3
                  ? k.level
                  : (halves[side]?.[id - side] ?? (fresh ? k.level : 255));
              const level = value <= 100 ? value : 0;
              const fault = fresh ? k.fault : value === 254;
              const captured = fresh && s.phase === 3 && k.down > 0 && !k.fault;
              const label = legend(bindings?.[k.shallow], data!.names);
              const deep = legend(bindings?.[k.deep], data!.names);
              return (
                <g
                  key={id}
                  role="button"
                  tabIndex={0}
                  aria-label={`キー ${id} ${label} / ${deep}`}
                  aria-pressed={id === selected}
                  transform={`rotate(${r / 100} ${rx} ${ry}) translate(${x} ${y})`}
                  onClick={() => select(id)}
                  onKeyDown={(e) => {
                    if (e.key === "Enter" || e.key === " ") {
                      e.preventDefault();
                      select(id);
                    }
                  }}
                >
                  <title>{`#${id} 浅 ${label} 深 ${deep}`}</title>
                  <rect
                    className="cap"
                    x="4"
                    y="4"
                    width={w - 8}
                    height={h - 8}
                    rx="12"
                    fill={fault ? "#ffd8cf" : captured ? "#bdedc5" : "#edf3f1"}
                  />
                  <rect
                    data-level={level}
                    x="7"
                    y={h - 7 - ((h - 14) * level) / 100}
                    width={w - 14}
                    height={((h - 14) * level) / 100}
                    rx="7"
                    fill="#49d5b1"
                  />
                  <text x={w / 2} y={h / 2 - 5}>
                    {label.length > 6 ? label.slice(0, 4) + "…" : label}
                  </text>
                  <text className="detail" x={w / 2} y={h / 2 + 25}>
                    {fresh
                      ? k.raw
                      : fault
                        ? "!"
                        : value <= 100
                          ? value + "%"
                          : deep.length > 7
                            ? deep.slice(0, 6) + "…"
                            : deep}
                  </text>
                </g>
              );
            })}
          </svg>
        </div>
      ) : (
        <p className="note">
          接続中のセンサーからキー位置を取得します。子機を接続した後は配列を再取得してください。
        </p>
      )}
      <p className="note">
        キーを選択して作動点を調整できます。上段は浅押し、下段は深押しの割り当てです。通知中は背景の高さが押し込み量を示します。
      </p>
      {adc && (
        <>
          <p>
            キーを離したまま片側ずつ校正を開始してください。約 0.5
            秒後に対象側の全キーを一つずつ底まで押し、緑になったことを確認して保存します。校正中はその側の磁気キー入力が停止し、3
            分で自動キャンセルされます。
          </p>
          {sensor && sensor.level !== 255 && clock - chosen.time < 1800 && (
            <p className="readout">
              キー {selected} 生 ADC <b>{sensor.raw}</b> 離鍵 {sensor.up}
              底打ち {sensor.down || "未測定"} 押し込み{" "}
              {sensor.level <= 100 ? sensor.level + "%" : "—"}{" "}
              {sensor.fault && "校正・配線を確認"}
            </p>
          )}
          {!Object.keys(sides).length && <p>ADC データを待っています</p>}
          {Object.entries(sides).map(([start, s]) => {
            const first = +start;
            const done = Object.values(s.keys).filter(
              (k) => k.down && !k.fault
            ).length;
            const stale =
              clock - s.time >= 1800 ||
              Object.values(s.keys).every((k) => k.level === 255);
            return (
              <div className="actions" key={first}>
                <b>{first === 1 ? "親機" : "子機"}</b>
                {stale ? (
                  "受信待ち"
                ) : (
                  <>
                    <span>
                      {
                        [
                          "待機中",
                          "起動時測定",
                          "離鍵値を測定中",
                          `底打ち ${done} / ${s.count}`,
                        ][s.phase]
                      }{" "}
                      {s.saved && s.phase === 0 ? "・保存済み" : ""}
                    </span>
                    {s.phase < 2 ? (
                      <button
                        disabled={busy || s.phase === 1 || active}
                        onClick={() => command(first, "startCalibration")}
                      >
                        校正開始
                      </button>
                    ) : (
                      <>
                        <button
                          disabled={busy || s.phase !== 3 || done !== s.count}
                          onClick={() => command(first, "saveCalibration")}
                        >
                          保存
                        </button>
                        <button
                          className="secondary"
                          disabled={busy}
                          onClick={() => command(first, "cancelCalibration")}
                        >
                          キャンセル
                        </button>
                      </>
                    )}
                    {s.result !== 0 && (
                      <span role="alert">
                        校正エラー {s.result}
                        。状態を確認して再試行してください。
                      </span>
                    )}
                  </>
                )}
              </div>
            );
          })}
        </>
      )}
    </section>
  );
}
