import { isUnlockRequiredError } from "@cormoran/zmk-studio-react-hook";
import { Request, Response } from "./proto/cormoran/hall/hall";
type Command = NonNullable<Request["requestType"]>;
export type Call = (command: Command) => Promise<Response | null>;

export async function invoke(call: Call, command: Command) {
  const reply = (await call(command))?.responseType;
  if (reply?.$case === "error") {
    const errors: Record<number, string> = {
      [-16]: "追加動作のキーを離してから再試行してください。",
      [-17]: "共通閾値と同じ追加閾値のキーがあります。別の値を選んでください。",
      [-28]:
        "設定の保存領域が不足しています。不要な個別設定を解除してください。",
    };
    if (errors[reply.value.code]) throw new Error(errors[reply.value.code]);
    throw new Error("設定を反映できませんでした (" + reply.value.code + ")");
  }
  if (reply?.$case !== command.$case)
    throw new Error(
      "応答が一致しません。ファームウェアと Web のバージョンを確認してください。"
    );
  return reply;
}

export function describe(error: unknown) {
  if (isUnlockRequiredError(error))
    return "キーボードで Studio のロックを解除して再試行してください。";
  return error instanceof Error
    ? error.message
    : "キーボードとの通信に失敗しました。";
}
