import { Backup, KeyCalibration } from "./Calibration";
import type { Pair } from "./endpoints";
import { useRef, useCallback, useContext, useEffect, useState } from "react";
import { ZMKAppContext } from "@cormoran/zmk-studio-react-hook";
import {
  call_rpc,
  type RpcConnection,
} from "@zmkfirmware/zmk-studio-ts-client";
import { legend } from "./legend";
import { readBehavior, type BehaviorOption } from "./behaviors";
import { Snapshot } from "./proto/cormoran/hall/hall";
import { type Call, invoke, describe } from "./rpc";

type Sensor = {
  time: number;
  stored: Pair | null;
  raw: number;
  filtered?: number;
  noise?: number;
  status?: number;
  up: number;
  down: number;
  position: number;
  level: number;
  fault: boolean;
};
type Half = {
  target: number;
  minSpan: number;
  token: number;
  count: number;
  phase: number;
  saved: boolean;
  pendingKey: number;
  result: number;
  layout: number;
  keys: Record<number, Sensor>;
  time: number;
};
type Halves = Record<number, Half>;
const base = (id: number) => (id > 40 ? 41 : 1);

const RECORD_BYTES = 12;
const MAX_PAGE_RECORDS = 4;
const READING_TTL_MS = 1800;

function pageRecordCount({ firstKey, count, sensors }: Snapshot) {
  const records = sensors.length / RECORD_BYTES;
  return Number.isInteger(records) &&
    records >= 1 &&
    records <= MAX_PAGE_RECORDS &&
    firstKey >= 1 &&
    count <= 40 &&
    firstKey + records <= base(firstKey) + count
    ? records
    : 0;
}

function mergePage(old: Halves, page: Snapshot, records: number): Halves {
  const { firstKey, count, phase, sensors, layout, result, saved } = page;
  const first = base(firstKey);
  const prior = old[first];
  const keys =
    prior?.phase === phase &&
    prior.token === page.token &&
    prior.target === page.target &&
    prior.layout === layout &&
    prior.count === count &&
    prior.minSpan === page.minSpan
      ? { ...prior.keys }
      : {};
  const time = Date.now();
  const view = new DataView(sensors.buffer, sensors.byteOffset, sensors.length);
  const words = (bytes: Uint8Array) =>
    bytes.length === records * 2
      ? new DataView(bytes.buffer, bytes.byteOffset, bytes.length)
      : undefined;
  const processed = words(page.filtered);
  const noise = words(page.noise);
  for (let index = 0; index < records; index++) {
    const i = index * RECORD_BYTES;
    keys[firstKey + index] = {
      stored: sensors[i + 7]
        ? {
            released: sensors[i + 10] * 16 + 8,
            bottom: sensors[i + 11] * 16 + 8,
          }
        : null,
      time,
      raw: view.getUint16(i, true),
      filtered: processed?.getUint16(index * 2, true),
      noise: noise?.getUint16(index * 2, true),
      status: page.status.length === records ? page.status[index] : undefined,
      up: view.getUint16(i + 2, true),
      down: view.getUint16(i + 4, true),
      position: sensors[i + 6],
      level: sensors[i + 8],
      fault: !!sensors[i + 9],
    };
  }
  return {
    ...old,
    [first]: {
      keys,
      count,
      phase,
      result,
      layout,
      saved,
      time,
      pendingKey: page.pendingKey,
      target: page.target,
      minSpan: page.minSpan,
      token: page.token,
    },
  };
}

const reasons = [
  "未測定",
  "安定",
  "離鍵値の変動が大きすぎます",
  "ADC が測定範囲外です",
  "押下中または校正範囲外です",
  "離鍵時のサンプル数が不足しています",
  "底打ちまでの変化量が不足しています",
];

function freshReading(k: Sensor | undefined, now: number): k is Sensor {
  return !!k && k.level !== 255 && now - k.time < READING_TTL_MS;
}

function measured(k: Sensor) {
  return !!k.down && !k.fault && (k.status === undefined || k.status === 1);
}

// Keep only the affected range. Restoring one key must not replace the
// zero-point corrections for the rest of the half.
type Change = {
  key: number;
  count: number;
  layout: number;
  token: number;
  before: Uint8Array;
  after: Uint8Array;
  redo: boolean;
};

function storedBytes(side: Half, key: number, length: number, now: number) {
  const bytes = new Uint8Array(length);
  for (let j = 0; j < length; j += 2) {
    const k = side.keys[key + j / 2];
    if (!freshReading(k, now)) return;
    if (k.stored) {
      bytes[j] = k.stored.released >> 4;
      bytes[j + 1] = k.stored.bottom >> 4;
    }
  }
  return bytes;
}

function matches(change: Change, side: Half, now: number) {
  if (
    side.phase !== 0 ||
    side.result ||
    side.layout !== change.layout ||
    side.count !== change.count ||
    side.token !== change.token
  )
    return false;
  const current = storedBytes(side, change.key, change.after.length, now);
  return current?.every((b, j) => b === change.after[j]);
}

function calibrationError(side: Half) {
  const failure = side.phase === 0 && side.target;
  if (failure && side.result === -34)
    return `キー ${side.target} の ADC が測定範囲外です。生 ADC 値と配線を確認してください。`;
  if (failure && side.result === -11)
    return `キー ${side.target} の離鍵値が安定しません。キーから手を離し、生 ADC 値の変動を確認して再試行してください。`;
  if (side.result === -22)
    return "校正エラー -22。離鍵時の ADC 値と選択した配列・キーを確認してください。";
  return `校正エラー ${side.result}。状態を確認して再試行してください。`;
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
  const behaviors = new Map<number, BehaviorOption>();
  for (const behaviorId of new Set(
    layers.flatMap((l) => l.bindings.map((b) => b.behaviorId))
  )) {
    if (!alive()) break;
    const behavior = await readBehavior(connection, behaviorId);
    if (behavior) behaviors.set(behaviorId, behavior);
  }
  return { layout, layers, behaviors, index: info.activeLayoutIndex };
}

type Props = {
  resetSelection: () => void;
  call: Call;
  index: number;
  selected: number;
  select: (id: number) => void;
  halves: Record<number, Uint8Array>;
};
export function Keyboard({
  resetSelection,
  call,
  index,
  selected,
  select,
  halves,
}: Props) {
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
  const [message, setMessage] = useState("");
  const [history, setHistory] = useState<Record<number, Change>>({});
  function remember(
    key: number,
    after: Uint8Array,
    token: number,
    redo = false
  ) {
    const first = base(key);
    const side = sides[first];
    const before = storedBytes(side, key, after.length, Date.now());
    if (!before) return;
    const unchanged = (j: number) =>
      before[j] === after[j] && before[j + 1] === after[j + 1];
    let start = 0,
      end = after.length;
    while (start < end && unchanged(start)) start += 2;
    if (start === end) return;
    while (unchanged(end - 2)) end -= 2;
    const change = {
      key: key + start / 2,
      token,
      layout: side.layout,
      count: side.count,
      before: before.slice(start, end),
      after: after.slice(start, end),
      redo,
    };
    setHistory((old) => ({ ...old, [first]: change }));
  }
  const pending = useRef<{
    token: number;
    first: number;
    layout: number;
    timer: number;
  } | null>(null);
  const clearWrite = useCallback(() => {
    if (pending.current) window.clearTimeout(pending.current.timer);
    pending.current = null;
  }, []);
  useEffect(() => clearWrite, [clearWrite]);
  async function write(key: number, endpoints: Uint8Array, redo = false) {
    const first = base(key),
      side = sides[first];
    if (pending.current || !side || side.phase !== 0) return;
    const token = crypto.getRandomValues(new Uint32Array(1))[0] || 1;
    setBusy(true);
    setError("");
    setMessage("保存結果を待っています");
    remember(key, endpoints, token, redo);
    pending.current = {
      token,
      first,
      layout: side.layout,
      timer: window.setTimeout(() => {
        clearWrite();
        setBusy(false);
        setMessage("");
        setError(
          "保存結果を確認できません。再接続して保存値を確認してください。"
        );
      }, 5000),
    };
    try {
      await invoke(call, {
        $case: "setCalibration",
        value: {
          key,
          layout: side.layout,
          count: side.count,
          endpoints,
          token,
        },
      });
    } catch (e) {
      if (pending.current?.token !== token) return;
      clearWrite();
      setBusy(false);
      setMessage("");
      setError(describe(e));
    }
  }
  const [clock, tick] = useState(0);
  const refresh = useCallback(() => {
    setMessage("");
    setError("");
    setSides({});
    setHistory({});
    setData(undefined);
    resetSelection();
    reload((n) => n + 1);
  }, [resetSelection]);
  useEffect(() => {
    if (!subscribe) return;
    let timer: number | undefined;
    const unsubscribe = subscribe({
      type: "keymap",
      callback: () => {
        window.clearTimeout(timer);
        timer = window.setTimeout(refresh, 100);
      },
    });
    return () => {
      window.clearTimeout(timer);
      unsubscribe();
    };
  }, [subscribe, refresh]);
  useEffect(() => {
    if (!connection) return;
    let live = true;
    void Promise.resolve().then(async () => {
      if (!live) return;
      try {
        const next = await readLayout(connection, () => live);
        if (live) {
          setSides({});
          setHistory({});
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
          const records = pageRecordCount(page);
          if (!records) return;
          if (data && page.layout !== data.index) {
            if (page.firstKey === 1) refresh();
            return;
          }
          const wait = pending.current;
          if (
            wait &&
            page.token === wait.token &&
            wait.first === base(page.firstKey) &&
            wait.layout === page.layout
          ) {
            clearWrite();
            setBusy(false);
            setMessage(page.result ? "" : "校正値を保存しました");
            if (page.result)
              setError("校正値を保存できませんでした (" + page.result + ")");
          }
          setSides((old) => mergePage(old, page, records));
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
      if (adc) void watch(false);
    };
  }, [subscribe, index, call, data, adc, refresh, clearWrite]);
  async function command(
    firstKey: number,
    op: "startCalibration" | "saveCalibration" | "cancelCalibration",
    key = 0,
    partial = false
  ) {
    setBusy(true);
    setError("");
    try {
      setMessage("");
      if (op === "startCalibration")
        await invoke(call, {
          $case: op,
          value: { firstKey, key, layout: sides[firstKey].layout },
        });
      else if (op === "saveCalibration") {
        const side = sides[firstKey];
        const start = side.target || firstKey;
        const bytes = storedBytes(
          side,
          start,
          side.target ? 2 : side.count * 2,
          Date.now()
        );
        if (bytes) {
          for (let j = 0; j < bytes.length; j += 2) {
            const k = side.keys[start + j / 2];
            if (measured(k)) {
              bytes[j] = k.up >> 4;
              bytes[j + 1] = k.down >> 4;
            }
          }
          remember(start, bytes, 0);
        }
        await invoke(call, { $case: op, value: { firstKey, partial } });
      } else await invoke(call, { $case: op, value: { firstKey } });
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
            attrs: data?.layout.keys[k.position],
          }))
        : []
    )
    .filter((item) => item.attrs && item.attrs.width > 0);
  const chosen = sides[base(selected)];
  const sensor = chosen?.keys[selected];
  const sensorFresh = freshReading(sensor, clock);
  const active =
    adc &&
    Object.values(sides).some(
      (s) => s.phase >= 2 && clock - s.time < READING_TTL_MS
    );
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
          onClick={refresh}
          disabled={active || busy}
        >
          配列を再取得
        </button>
        <button className="secondary" onClick={() => select(0)}>
          全キー共通に戻る
        </button>
        <button
          disabled={active || busy}
          onClick={() => {
            tick(Date.now());
            setAdc(!adc);
          }}
        >
          {adc ? "ADC 表示を終了" : "生 ADC・校正"}
        </button>
      </div>
      {error && <p className="note">{error}</p>}
      {!adc &&
        Object.values(sides).some((s) => s.phase === 0 && s.pendingKey > 0) && (
          <p className="readout">
            校正または起動時の測定が完了していない側の磁気入力を停止しています。「生
            ADC・校正」で確認してください。
          </p>
        )}
      {keys.length > 0 ? (
        <div className="board">
          <svg
            viewBox={[left, top, width, height].join(" ")}
            aria-label="磁気スイッチ配列"
          >
            {keys.map(({ id, k, side, attrs }) => {
              const { x, y, width: w, height: h, r, rx, ry } = attrs!;
              const s = sides[side];
              const fresh = adc && freshReading(k, clock);
              const value =
                fresh && s.phase === 3
                  ? k.level
                  : (halves[side]?.[id - side] ?? (fresh ? k.level : 255));
              const level = value <= 100 ? value : 0;
              const fault = fresh ? k.fault : value === 254;
              const captured =
                fresh &&
                (!s.target || s.target === id) &&
                s.phase === 3 &&
                measured(k);
              const binding = bindings?.[k.position];
              const option = binding && data!.behaviors.get(binding.behaviorId);
              const move = binding && option?.name === "Hall Move";
              const direction = move
                ? (option.param2.find((c) => c.value === binding.param2)
                    ?.label ?? "#" + binding.param2)
                : "";
              const device = move
                ? (option.param1.find((c) => c.value === binding.param1)
                    ?.label ?? "#" + binding.param1)
                : "";
              const label = move
                ? [option.name, device, direction].join(" ")
                : legend(binding, option?.name);
              return (
                <g
                  key={id}
                  role="button"
                  tabIndex={0}
                  aria-label={`キー ${id} ${label}`}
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
                  <title>{`#${id} ${label}`}</title>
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
                    {move
                      ? direction.replace("スクロール ", "WH ")
                      : label.length > 6
                        ? label.slice(0, 4) + "…"
                        : label}
                  </text>
                  <text className="detail" x={w / 2} y={h / 2 + 25}>
                    {fresh
                      ? k.raw
                      : fault
                        ? "!"
                        : value <= 100
                          ? value + "%"
                          : move
                            ? "#" + binding.param1
                            : ""}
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
        キーを選択して作動点を調整できます。表示は標準キーマップの割り当てです。通知中は背景の高さが押し込み量を示します。
      </p>
      {adc && (
        <>
          <p>
            生 ADC
            の受信中は磁気キー入力が停止します。全キーを離して片側ずつ校正を開始し、約
            0.5
            秒後に対象キーを一つずつ底まで押してください。緑になったら保存し、全キーを離して「ADC
            表示を終了」を押してください。校正は 3 分で自動キャンセルされます。
          </p>
          {sensorFresh && (
            <p className="readout">
              キー {selected} 生 ADC <b>{sensor.raw}</b>{" "}
              {sensor.filtered !== undefined && (
                <>
                  フィルター後 <b>{sensor.filtered}</b>{" "}
                </>
              )}
              {!!sensor.status && (
                <>
                  離鍵時の変動幅 {sensor.noise ?? "—"} ADC（
                  {reasons[sensor.status] ?? "不明"}）{" "}
                </>
              )}
              離鍵 {sensor.up}
              底打ち {sensor.down || "未測定"} 押し込み{" "}
              {sensor.level <= 100 ? sensor.level + "%" : "—"}{" "}
              {sensor.fault && "校正・配線を確認"}
            </p>
          )}
          {sensorFresh && chosen.phase === 0 && (
            <KeyCalibration
              key={[selected, chosen.layout, chosen.token].join("-")}
              id={selected}
              raw={sensor.raw}
              up={sensor.up}
              down={sensor.down}
              stored={sensor.stored}
              minSpan={chosen.minSpan}
              disabled={busy || active}
              start={() =>
                command(base(selected), "startCalibration", selected)
              }
              write={write}
            />
          )}
          {message && <p role="status">{message}</p>}
          {!Object.keys(sides).length && <p>ADC データを待っています</p>}
          {Object.entries(sides).map(([start, s]) => {
            const first = +start;
            const required = s.target ? 1 : s.count;
            const group = s.target
              ? [s.keys[s.target]].filter(Boolean)
              : Object.values(s.keys);
            const done = group.filter(
              (k) => freshReading(k, clock) && measured(k)
            ).length;
            const partial =
              s.phase === 3 &&
              !s.target &&
              done > 0 &&
              done < required &&
              group.length === required &&
              group.every(
                (k) => freshReading(k, clock) && k.status !== undefined
              );
            const problems = Object.entries(s.keys).filter(
              ([, k]) =>
                freshReading(k, clock) &&
                (k.status ?? 0) > 1 &&
                !(s.phase === 3 && k.status === 6 && !k.down)
            );
            const change = history[first];
            const sideName = first === 1 ? "親機" : "子機";
            const stale =
              clock - s.time >= READING_TTL_MS ||
              Object.values(s.keys).every((k) => k.level === 255);
            return (
              <div key={first}>
                <div className="actions">
                  <b>{first === 1 ? "親機" : "子機"}</b>
                  {stale ? (
                    "受信待ち"
                  ) : (
                    <>
                      <span>
                        {s.phase >= 2 && s.target
                          ? "キー " + s.target + " ・ "
                          : ""}
                        {
                          [
                            "待機中",
                            "起動時測定",
                            "離鍵値を測定中",
                            `底打ち ${done} / ${required}`,
                          ][s.phase]
                        }{" "}
                        {s.saved && s.phase === 0 ? "・保存済み" : ""}
                        {s.phase === 0 && s.pendingKey > 0 && (
                          <strong>
                            {" "}
                            ・入力停止中（キー {s.pendingKey}{" "}
                            {s.keys[s.pendingKey]?.stored === null
                              ? "未校正"
                              : "離鍵値を確認中"}
                            ）
                          </strong>
                        )}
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
                            disabled={
                              busy || s.phase !== 3 || done !== required
                            }
                            onClick={() => command(first, "saveCalibration")}
                          >
                            保存
                          </button>
                          {partial && (
                            <>
                              <button
                                disabled={busy}
                                onClick={() =>
                                  command(first, "saveCalibration", 0, true)
                                }
                              >
                                測定できたキーだけ保存
                              </button>
                              <small>
                                残りのキーは保存値を変更しません。未校正のキーがある側は入力停止のままです。
                              </small>
                            </>
                          )}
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
                        <span role="alert">{calibrationError(s)}</span>
                      )}
                    </>
                  )}
                </div>
                {!stale && !!problems.length && (
                  <ul className="calibration-issues">
                    {problems.map(([id, k]) => (
                      <li key={id}>
                        <button
                          className="secondary"
                          onClick={() => select(+id)}
                        >
                          キー {id}
                        </button>
                        <span>
                          {reasons[k.status!] ?? "測定エラー"}（離鍵時の変動幅{" "}
                          {k.noise ?? "—"} ADC）
                        </span>
                      </li>
                    ))}
                  </ul>
                )}
                {!stale && change && matches(change, s, clock) && (
                  <button
                    className="secondary"
                    disabled={busy || active}
                    onClick={() => {
                      if (matches(change, s, Date.now()))
                        void write(change.key, change.before, !change.redo);
                    }}
                  >
                    {sideName}の校正を{change.redo ? "やり直す" : "元に戻す"}
                  </button>
                )}
                {s.phase === 0 && !stale && (
                  <Backup
                    key={s.layout}
                    scope={{
                      first,
                      layout: s.layout,
                      count: s.count,
                      minSpan: s.minSpan,
                    }}
                    keys={Array.from(
                      { length: s.count },
                      (_, i) => s.keys[first + i]?.stored ?? null
                    )}
                    write={write}
                    disabled={
                      busy ||
                      active ||
                      Object.keys(s.keys).length !== s.count ||
                      Object.values(s.keys).some((k) => !freshReading(k, clock))
                    }
                  />
                )}
              </div>
            );
          })}
        </>
      )}
    </section>
  );
}
