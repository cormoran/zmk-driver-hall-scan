# Hall Scan

Chrome または Edge で HTTPS か localhost 上のページを開き、USB または Bluetooth で接続します。
Studio のロックを解除すると、共通設定が表示されます。設定対象をキーに切り替えると
個別に設定できます。キー番号は親機が 1〜40、子機が 41〜80 です。
各側の使用スロットを順に A、B と数え、空の入力は飛ばします。実装されていない番号も
予約されています。保存先が RAM の場合は設定画面に注意が表示されます。

入力モニターの閾値は作動点とは別です。通知を開始すると、指定した値以上のキーを
表示します。全キーの値を確認する場合は 0% にしてください。校正または測定に問題がある
キーには警告を表示します。入力値の通知周期は約 50 ms です。Web は 4 秒ごとに購読を更新し、最後の更新から 10 秒で通知が止まります。

## 開発

Node.js 24、Git、protoc を用意し、web ディレクトリで次を実行します。

```sh
NPM_CONFIG_ALLOW_GIT=all npm ci
npm run generate
npm run dev
```

型定義は ../proto から生成されます。変更後は次を実行します。

```sh
npm run lint
npm test -- --runInBand
VITE_BASE=/ npm run build
VITE_BASE=/zmk-driver-hall-scan/ npm run build
```

Renode を使う E2E はモジュール直下で実行します。

```sh
west zmk-web-e2e --elf build/web_e2e/zephyr/zmk.elf -- npm --prefix web run e2e
```
