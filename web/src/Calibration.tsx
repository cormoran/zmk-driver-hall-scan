import { useState } from "react";
import { describe } from "./rpc";

import { type Pair, type Scope, parseBackup, encodePair } from "./endpoints";
type Write = (key: number, endpoints: Uint8Array) => void;

export function Backup({
  scope,
  keys,
  write,
  disabled,
}: {
  scope: Scope;
  keys: (Pair | null)[];
  write: Write;
  disabled: boolean;
}) {
  const [error, setError] = useState("");
  const [pending, setPending] = useState<Uint8Array>();
  const side = scope.first === 1 ? "親機" : "子機";
  function download() {
    const json = JSON.stringify(
      {
        format: "hall-calibration-v1",
        first: scope.first,
        layout: scope.layout,
        keys,
      },
      null,
      2
    );
    const a = document.createElement("a");
    a.href = URL.createObjectURL(
      new Blob([json], { type: "application/json" })
    );
    a.download =
      "hall-layout-" + scope.layout + "-side-" + scope.first + ".json";
    a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 1000);
  }
  return (
    <div className="backup">
      <button className="secondary" disabled={disabled} onClick={download}>
        {side}をエクスポート
      </button>
      <label>
        {side}をインポート
        <input
          type="file"
          accept=".json,application/json"
          disabled={disabled}
          onChange={async (e) => {
            const file = e.target.files?.[0];
            e.target.value = "";
            setError("");
            setPending(undefined);
            if (!file) return;
            try {
              if (file.size > 65536)
                throw new Error("ファイルが大きすぎます。");
              setPending(parseBackup(await file.text(), scope));
            } catch (err) {
              setError(
                err instanceof SyntaxError
                  ? "JSON を読み取れません。"
                  : describe(err)
              );
            }
          }}
        />
      </label>
      {pending && (
        <>
          <span>
            {side}の {scope.count}{" "}
            キーを上書きします。未設定のキーは初期値に戻ります。
          </span>
          <button
            disabled={disabled}
            onClick={() => {
              write(scope.first, pending);
              setPending(undefined);
            }}
          >
            復元を実行
          </button>
          <button className="secondary" onClick={() => setPending(undefined)}>
            取り消す
          </button>
        </>
      )}
      {error && <span role="alert">{error}</span>}
    </div>
  );
}

export function KeyCalibration({
  id,
  raw,
  up,
  down,
  minSpan,
  stored,
  write,
  disabled,
  start,
}: {
  id: number;
  raw: number;
  up: number;
  down: number;
  minSpan: number;
  stored: Pair | null;
  write: Write;
  disabled: boolean;
  start: () => void;
}) {
  const [released, setReleased] = useState(String(stored?.released ?? up));
  const [bottom, setBottom] = useState(String(stored?.bottom ?? down));
  const [reset, setReset] = useState(false);
  let bytes: Uint8Array | undefined;
  let message = "";
  try {
    bytes = encodePair(
      { released: Number(released), bottom: Number(bottom) },
      minSpan
    );
    message =
      "保存後の離鍵値 " +
      (bytes[0] * 16 + 8) +
      " / 底打ち値 " +
      (bytes[1] * 16 + 8);
  } catch (err) {
    message = describe(err);
  }
  const invalid = raw <= 0 || raw >= 4095;
  return (
    <div className="calibration">
      <div className="actions">
        <b>キー {id} の校正</b>
        <button disabled={disabled} onClick={start}>
          このキーだけ再校正
        </button>
      </div>
      <div className="endpoints">
        {(["released", "bottom"] as const).map((field) => {
          const release = field === "released";
          const label = release ? "離鍵値" : "底打ち値";
          const change = release ? setReleased : setBottom;
          return (
            <div key={field}>
              <b>{label}</b>
              <p>
                保存値 {stored?.[field] ?? "未設定"} 適用中{" "}
                {release ? up : down}
              </p>
              <label>
                {label}を編集
                <input
                  type="number"
                  min="1"
                  max="4094"
                  disabled={disabled}
                  value={release ? released : bottom}
                  onChange={(e) => change(e.target.value)}
                />
              </label>
              <button
                className="secondary"
                disabled={disabled || invalid}
                onClick={() => change(String(raw))}
              >
                生 ADC を{label}に採用
              </button>
            </div>
          );
        })}
      </div>
      <p className="note">
        {message}。保存時に 16
        刻みの中央値に丸めます。極性の指定は適用中の値に反映されます。
      </p>
      <div className="actions">
        <button
          disabled={disabled || !bytes}
          onClick={() => bytes && write(id, bytes)}
        >
          このキーを保存
        </button>
        {reset ? (
          <>
            <span>キー {id} の保存値を削除します。</span>
            <button
              disabled={disabled}
              onClick={() => {
                write(id, new Uint8Array(2));
                setReset(false);
              }}
            >
              初期値に戻す
            </button>
            <button className="secondary" onClick={() => setReset(false)}>
              取り消す
            </button>
          </>
        ) : (
          <button
            className="secondary"
            disabled={disabled || !stored}
            onClick={() => setReset(true)}
          >
            このキーをリセット
          </button>
        )}
      </div>
    </div>
  );
}
