import { encodePair, parseBackup } from "../src/endpoints";
const scope = { first: 41, layout: 1, count: 2, minSpan: 64 };
const doc = {
  format: "hall-calibration-v1",
  first: 41,
  layout: 1,
  keys: [null, { released: 3000, bottom: 1000 }],
};
it("restores unset and falling keys without changing bins", () => {
  expect([...parseBackup(JSON.stringify(doc), scope)]).toEqual([0, 0, 187, 62]);
});
it("rejects incompatible and malformed backups before writing", () => {
  for (const change of [
    { first: 1 },
    { layout: 0 },
    { format: "other" },
    { keys: [] },
    { keys: [null, {}] },
    { keys: [null, { released: 130, bottom: 132 }] },
  ])
    expect(() =>
      parseBackup(JSON.stringify({ ...doc, ...change }), scope)
    ).toThrow();
});
it("checks ADC rails and the quantized minimum span", () => {
  for (const released of [0, 4095, NaN, 400.2, 1000])
    expect(() => encodePair({ released, bottom: 1050 }, 64)).toThrow();
  expect([...encodePair({ released: 1000, bottom: 1064 }, 64)]).toEqual([
    62, 66,
  ]);
});
