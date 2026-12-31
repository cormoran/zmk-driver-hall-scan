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
      </details>
    </footer>
  </StrictMode>
);
