import type { BehaviorBinding } from "@zmkfirmware/zmk-studio-ts-client/keymap";

export function legend(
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
