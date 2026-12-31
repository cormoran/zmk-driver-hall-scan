import noaLicense from "../../LICENSES/LiTomNoa.txt?raw";
import kscanLicense from "../../LICENSES/zmk-driver-kscan-he.txt?raw";
import { StrictMode } from "react";
import { createRoot } from "react-dom/client";
import App from "./App.tsx";
import heLicense from "../../LICENSES/zmk-feature-hall-effect.txt?raw";

createRoot(document.getElementById("root")!).render(
  <StrictMode>
    <App />
    <footer className="licenses">
      <details>
        <summary>謝辞とライセンス</summary>
        <p>
          <a
            href="https://github.com/cr3eperall/zmk-feature-hall-effect"
            target="_blank"
            rel="noreferrer"
          >
            cr3eperall / zmk-feature-hall-effect
          </a>{" "}
          の信号処理、アナログ入力、走査方式を参考にしました。
        </p>
        <pre>{heLicense}</pre>
        <p>
          <a href="https://github.com/pukuhei/LiTomNoa/tree/438f6e2b7b22017d96196a3da57372b386f3fc07/modules/zmk-driver-kscan-he">
            pukuhei / LiTomNoa
          </a>
          と{" "}
          <a href="https://github.com/gohanda11/zmk-driver-kscan-he">
            gohanda11 / zmk-driver-kscan-he
          </a>{" "}
          の校正、押し分け、走査と通知の設計を参考にしました。
        </p>
        <pre>{kscanLicense}</pre>
        <pre>{noaLicense}</pre>
      </details>
    </footer>
  </StrictMode>
);
