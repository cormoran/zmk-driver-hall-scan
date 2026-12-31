import { useEffect, useState } from "react";
import { Tuning } from "./proto/cormoran/hall/hall";
import { describe, invoke, type Call } from "./rpc";

type Props = { keyId: number; call: Call };

export function TuningPanel({ keyId, call }: Props) {
  const [open, setOpen] = useState(false);
  return (
    <section className="tuning">
      <button
        type="button"
        className="tuning-toggle"
        aria-expanded={open}
        onClick={() => setOpen(!open)}
      >
        <span>入力補正・ラピッドトリガー</span>
        <span className="scope">{keyId ? `キー ${keyId}` : "全キー共通"}</span>
        <span aria-hidden="true">{open ? "−" : "＋"}</span>
      </button>
      {open && <Settings key={keyId} keyId={keyId} call={call} />}
    </section>
  );
}

type Draft = { tuning: Tuning; overridden: boolean };
async function readTuning(
  call: Call,
  command: Extract<Parameters<Call>[0], { $case: "getTuning" | "setTuning" }>
): Promise<Draft> {
  const reply = await invoke(call, command);
  if (!("tuning" in reply.value) || !reply.value.tuning)
    throw new Error("入力補正の設定を取得できませんでした。");
  const { tuning, overridden } = reply.value;
  return { tuning, overridden };
}

function Settings({ keyId, call }: Props) {
  const [saved, setSaved] = useState<Draft>();
  const [draft, setDraft] = useState<Draft>();
  const [busy, setBusy] = useState(true);
  const [error, setError] = useState("");
  const [message, setMessage] = useState("");
  const [attempt, retry] = useState(0);

  useEffect(() => {
    let active = true;
    async function load() {
      await Promise.resolve();
      if (!active) return;
      try {
        const data = await readTuning(call, {
          $case: "getTuning",
          value: { key: keyId },
        });
        if (active) {
          setSaved(data);
          setDraft(data);
        }
      } catch (e) {
        if (active) setError(describe(e));
      } finally {
        if (active) setBusy(false);
      }
    }
    void load();
    return () => {
      active = false;
    };
  }, [call, keyId, attempt]);

  if (!draft || !saved)
    return busy ? (
      <p>入力補正を読み込み中…</p>
    ) : (
      <>
        <p role="alert">{error}</p>
        <button
          onClick={() => {
            setError("");
            setBusy(true);
            retry(attempt + 1);
          }}
        >
          再読み込み
        </button>
      </>
    );

  const { tuning: t, overridden } = draft;
  const global = !keyId;
  const enabled = t.press > 0;
  const validStroke =
    t.strokeUm === 0 ||
    (Number.isInteger(t.strokeUm) && t.strokeUm >= 1000 && t.strokeUm <= 10000);
  const validCurve = t.curve25 < t.curve50 && t.curve50 < t.curve75;
  const editable = global || overridden;

  function edit(patch: Partial<Tuning>, override = overridden) {
    setMessage("");
    setError("");
    setDraft({ tuning: { ...t, ...patch }, overridden: override });
  }

  async function save() {
    setBusy(true);
    setMessage("");
    setError("");
    try {
      const tuning = global
        ? t
        : overridden
          ? Tuning.create({ press: t.press, release: t.release })
          : undefined;
      const result = await readTuning(call, {
        $case: "setTuning",
        value: { key: keyId, tuning },
      });
      setSaved(result);
      setDraft(result);
      setMessage(
        global
          ? "入力補正を反映しました"
          : result.overridden
            ? `キー ${keyId} のラピッドトリガーを設定しました`
            : `キー ${keyId} のラピッドトリガーを共通設定に戻しました`
      );
    } catch (e) {
      setError(describe(e));
    } finally {
      setBusy(false);
    }
  }

  // Rapid Trigger and hysteresis are relative to the active stroke after dead zones.
  const stroke = validStroke ? t.strokeUm : 0;
  const active = (stroke * (100 - t.top - t.bottom)) / 100;
  function slider(
    field: keyof Tuning,
    label: string,
    min: number,
    max: number,
    span = stroke
  ) {
    const value = t[field];
    return (
      <label>
        {label}
        <strong>
          {value}%{span ? ` ≈ ${((span * value) / 100000).toFixed(2)} mm` : ""}
        </strong>
        <input
          type="range"
          aria-label={label}
          min={min}
          max={max}
          value={value}
          onChange={(e) => edit({ [field]: e.currentTarget.valueAsNumber })}
        />
      </label>
    );
  }

  return (
    <>
      <div className="tuning-grid">
        {global && (
          <>
            <fieldset disabled={busy}>
              <legend>信号とストローク</legend>
              <label>
                ノイズフィルター
                <select
                  value={t.filter}
                  onChange={(e) => edit({ filter: Number(e.target.value) })}
                >
                  <option value={0}>オフ</option>
                  <option value={1}>中央値</option>
                  <option value={2}>中央値＋平滑化（弱）</option>
                  <option value={3}>中央値＋平滑化（強）</option>
                </select>
              </label>
              <p className="note">
                強くすると揺れが減る一方で、入力が遅れることがあります。
              </p>
              <label>
                総ストローク（µm）
                <strong>{stroke ? `${stroke / 1000} mm` : "未指定"}</strong>
                <input
                  type="number"
                  aria-label="総ストローク（µm）"
                  min={0}
                  max={10000}
                  step={1}
                  value={Number.isFinite(t.strokeUm) ? t.strokeUm : ""}
                  onChange={(e) =>
                    edit({ strokeUm: e.currentTarget.valueAsNumber })
                  }
                />
              </label>
              <p className="note">
                0 で未指定。1,000〜10,000 µm で距離の目安を表示します。
              </p>
              {!validStroke && (
                <p role="alert">
                  0 または 1,000〜10,000 の整数を指定してください。
                </p>
              )}
              {slider("top", "離鍵側の無効域", 0, 30)}
              {slider("bottom", "底打ち側の無効域", 0, 30)}
              {slider("hysteresis", "ヒステリシス", 1, 10, active)}
              <p className="note">
                固定の作動点からこの幅を超えて戻すと解除します。完全に離すと必ず解除されます。
              </p>
            </fieldset>
            <fieldset disabled={busy}>
              <legend>押し込み量の補正曲線</legend>
              <p className="note">
                横軸は離鍵から底打ちまでの ADC
                変化率、縦軸は無効域を除く前の移動距離です。
              </p>
              <svg
                className="curve"
                viewBox="-12 -7 120 116"
                role="img"
                aria-label="押し込み量の補正曲線"
              >
                <rect width="100" height="100" fill="#f2f7f5" />
                <rect width="100" height={t.bottom} fill="#d7e7e2" />
                <rect
                  y={100 - t.top}
                  width="100"
                  height={t.top}
                  fill="#d7e7e2"
                />
                <path
                  d="M0 0V100H100M25 0V100M50 0V100M75 0V100"
                  stroke="#9db8af"
                  fill="none"
                  strokeWidth=".5"
                />
                <path d="M0 100L100 0" stroke="#6d8e83" strokeDasharray="3 3" />
                <polyline
                  points={`0,100 25,${100 - t.curve25} 50,${100 - t.curve50} 75,${100 - t.curve75} 100,0`}
                  stroke={validCurve ? "#10735f" : "#a2331d"}
                  strokeWidth="2"
                  fill="none"
                />
                {[t.curve25, t.curve50, t.curve75].map((v, i) => (
                  <circle
                    key={i}
                    cx={25 * (i + 1)}
                    cy={100 - v}
                    r="2.4"
                    fill="#123731"
                  />
                ))}
                <text x="-11" y="3">
                  100
                </text>
                <text x="-4" y="107">
                  0
                </text>
                <text x="94" y="107">
                  100
                </text>
              </svg>
              {slider("curve25", "ADC 25% 時", 1, 99)}
              {slider("curve50", "ADC 50% 時", 1, 99)}
              {slider("curve75", "ADC 75% 時", 1, 99)}
              {!validCurve && (
                <p role="alert">25%、50%、75% の順に値を大きくしてください。</p>
              )}
              <button
                className="secondary"
                onClick={() => edit({ curve25: 25, curve50: 50, curve75: 75 })}
              >
                直線に戻す
              </button>
            </fieldset>
          </>
        )}
        <fieldset disabled={busy}>
          <legend>ラピッドトリガー</legend>
          <p className="note">
            標準動作の初回は通常の作動点で入力します。その後は最も深い位置からの戻り量で解除し、最も浅い位置からの押し込み量で再入力します。追加動作には影響しません。
          </p>
          {!global && (
            <>
              <label>
                <input
                  type="checkbox"
                  checked={overridden}
                  onChange={(e) => edit(saved.tuning, e.target.checked)}
                />
                キー {keyId} だけ上書きする
              </label>
              {!overridden && saved.overridden && (
                <p className="note">
                  反映すると上書きを削除し、全キー共通の値を読み込みます。
                </p>
              )}
              <p className="note">
                フィルターや補正曲線を変更するには、設定対象を「全キー共通」に戻してください。
              </p>
            </>
          )}
          {(editable || !saved.overridden) && (
            <fieldset disabled={!editable}>
              <label>
                <input
                  type="checkbox"
                  checked={enabled}
                  onChange={(e) => {
                    const value = e.target.checked ? 5 : 0;
                    edit({ press: value, release: value });
                  }}
                />
                ラピッドトリガーを有効にする
              </label>
              {enabled && (
                <>
                  {slider("release", "解除に必要な戻り量", 1, 15, active)}
                  {slider("press", "再入力に必要な押し込み量", 1, 15, active)}
                  <p className="note">
                    値を小さくすると、わずかな動きにも反応します。
                  </p>
                </>
              )}
            </fieldset>
          )}
        </fieldset>
      </div>
      {error && <p role="alert">{error}</p>}
      <div className="actions">
        <button
          disabled={
            busy ||
            !validCurve ||
            !validStroke ||
            (!editable && !saved.overridden)
          }
          onClick={save}
        >
          {global ? "入力補正を反映" : "ラピッドトリガーを反映"}
        </button>
        {message && <span role="status">{message}</span>}
      </div>
    </>
  );
}
