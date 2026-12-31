import {
  call_rpc,
  type RpcConnection,
} from "@zmkfirmware/zmk-studio-ts-client";

const wheelLabels = new Map([
  [4, "スクロール ↑"],
  [5, "スクロール ↓"],
  [6, "スクロール →"],
  [7, "スクロール ←"],
]);

type Choice = { value: number; label: string };
function choices(values?: { constant?: number; name: string }[]): Choice[] {
  if (!values?.every((v) => v.constant !== undefined)) return [];
  return values.map((v) => ({
    value: v.constant!,
    label: v.name || String(v.constant),
  }));
}

export type BehaviorOption = {
  id: number;
  name: string;
  keyboard: boolean;
  param1: Choice[];
  param2: Choice[];
};

// Behavior IDs are local to one firmware. Share in-flight requests between
// the key legends and editor, but retry unavailable metadata next time.
const catalogs = new WeakMap<
  RpcConnection,
  Map<number, Promise<BehaviorOption | undefined>>
>();
export function readBehavior(connection: RpcConnection, id: number) {
  let cache = catalogs.get(connection);
  if (!cache) {
    cache = new Map();
    catalogs.set(connection, cache);
  }
  const known = cache.get(id);
  if (known) return known;
  const request = fetchBehavior(connection, id).catch(() => undefined);
  cache.set(id, request);
  void request.then((value) => {
    if (!value) cache.delete(id);
  });
  return request;
}

async function fetchBehavior(
  connection: RpcConnection,
  id: number
): Promise<BehaviorOption | undefined> {
  const detail = (
    await call_rpc(connection, {
      behaviors: { getBehaviorDetails: { behaviorId: id } },
    })
  ).behaviors?.getBehaviorDetails;
  if (!detail) return undefined;
  const parameters =
    detail.metadata.length === 1 ? detail.metadata[0] : undefined;
  const param2 = choices(parameters?.param2);
  if (detail.displayName === "Hall Move") {
    for (const direction of param2)
      direction.label = wheelLabels.get(direction.value) ?? direction.label;
  }
  return {
    id,
    name: detail.displayName || "#" + id,
    param1: choices(parameters?.param1),
    param2,
    keyboard: detail.metadata.some((m) => m.param1.some((p) => p.hidUsage)),
  };
}
