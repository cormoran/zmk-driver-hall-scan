export type Pair = { released: number; bottom: number };
export type Scope = {
  first: number;
  layout: number;
  count: number;
  minSpan: number;
};

export function encodePair(p: Pair, minSpan: number) {
  const values = [p.released, p.bottom];
  if (!values.every((x) => Number.isInteger(x) && x >= 1 && x <= 4094))
    throw new Error("1〜4094 の整数を入力してください。");
  const bytes = Uint8Array.from(values, (x) => x >> 4);
  if (bytes[0] === bytes[1] || Math.abs(bytes[0] - bytes[1]) * 16 < minSpan)
    throw new Error(
      "保存後の離鍵値と底打ち値の差を " + minSpan + " 以上にしてください。"
    );
  return bytes;
}

export function parseBackup(text: string, scope: Scope) {
  const doc = JSON.parse(text);
  if (
    doc?.format !== "hall-calibration-v1" ||
    doc.layout !== scope.layout ||
    doc.first !== scope.first ||
    !Array.isArray(doc.keys) ||
    doc.keys.length !== scope.count
  )
    throw new Error("形式、配列、対象側またはキー数が一致しません。");
  const bytes = new Uint8Array(2 * scope.count);
  doc.keys.forEach((pair: Pair | null, i: number) => {
    if (pair !== null) bytes.set(encodePair(pair, scope.minSpan), 2 * i);
  });
  return bytes;
}
