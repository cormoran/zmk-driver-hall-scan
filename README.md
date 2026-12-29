# zmk-driver-hall-scan

磁気スイッチ 1 個を通常の ZMK キー 2 個として扱うモジュールです。
浅押しと深押しに別々の behavior を割り当て、Web から作動点を変更できます。
左右の MCU が自分のセンサーを走査します。キーイベントは通常の ZMK 経路を通ります。

## 組み込み

カスタム Studio RPC と分割イベント中継に対応する
[cormoran/zmk](https://github.com/cormoran/zmk) の
`main+custom-studio-protocol` を使用します。検証時点の ZMK は `1e342d5` です。
キーボードの west.yml の projects に次の項目を追加し、依存を更新します。
非公開リポジトリの取得には読み取り権限が必要です。

```yaml
- name: zmk-driver-hall-scan
  url: https://github.com/cormoran/zmk-driver-hall-scan
  revision: codex/init-driver-hall-scan
  import: true
```

実装ブランチを取り込んだ後は revision に main または検証済みコミットを指定できます。
分割構成は左を親機、右を子機とし、通常の split 設定に次を追加します。
通信経路はキーボード側で選び、走査用のピンと重複させないでください。

```ini
# 両側
CONFIG_ZMK_HALL=y
CONFIG_ZMK_SPLIT_RELAY_EVENT=y
CONFIG_ZMK_KSCAN_EVENT_QUEUE_SIZE=80

# 親機のみ
CONFIG_ZMK_STUDIO=y
CONFIG_ZMK_HALL_STUDIO_RPC=y
CONFIG_ZMK_STUDIO_RPC_RX_BUF_SIZE=128
CONFIG_ZMK_STUDIO_RPC_TX_BUF_SIZE=128
```

USB 接続なら親機に `studio-rpc-usb-uart` スニペットを追加し、
キーマップに `&studio_unlock` を割り当てます。単体構成では分割設定を省きます。
既存の kscan やレイアウトと競合しないようにして、シールドの overlay から
コントローラーと配列を 1 ファイルずつ読み込みます。

```dts
#include <hall/xiao_ble.dtsi>
#include <hall/left-jis.dtsi>
```

右側は `right-jis.dtsi`、US 配列は `left-us.dtsi` と `right-us.dtsi`、
RP2040 Plus は `xiao_rp2040.dtsi` を選びます。
[配線、全スロット表、位置番号](dts/hall/README.md) を参照してください。
サンプルの Studio 配置は走査順のグリッドで、上段が浅押し、下段が深押しです。

## キーマップと校正

浅押しで行 0 が押され、さらに押すと行 1 も押されます。離すと深い側から順に解除します。
一度に両方の境界を越えた場合も順番は同じです。たとえば JIS の SWL31 は
位置 0 に `&kp LSHIFT`、位置 114 に `&kp A` を置くと、浅押しで Shift、
深押しで Shift+A になります。浅押しに文字を割り当てると深押しに達する前に
その文字も入力されます。片方だけ使う場合はもう片方に `&none` を置きます。
各レイヤーには JIS で 148 個、US で 144 個の binding を用意します。

**実機では使用前に校正してください。** 例の 1000 / 3000 は仮値です。
各キーの離鍵時と底打ち時の 12 bit ADC 値を測定し、各側の `&hall_kscan` の
`released` と `bottom` 配列を置き換えます。押し込みで値が下がるセンサーにも対応します。
押し込み率は `(sample - released) / (bottom - released)` を 0〜100% に制限した整数です。
校正幅が `min-span`（既定 64）未満、ADC 端点（0 / 4095）、読み出し失敗の場合は
該当キーを解除してモニターに異常を表示します。フレーム取得失敗時はその側の全キーを解除します。
ADC 端点より内側で生じるセンサー自体の飽和は実測で確認します。
整定 10 µs と解放 3 µs も暫定値です。実測して `settle-us`、`release-us` を設定します。
`poll-ms` は 1 フレーム完了後の待ち時間で、既定は 2 ms です。

## Web 設定

Studio RPC の要求と応答を操作別の `oneof` に変更しました。旧形式との互換性がないため、
ファームウェアと Web は同じリビジョンのものを使用してください。

[Web の起動手順](web/README.md) に従い、Chrome または Edge で親機に接続します。
初期値は浅押し 25%、深押し 75%。3% 以上で浅押しより深押しを大きく設定します。
解除は各閾値より 2 ポイント低い値を下回ったときです。キー単位の上書きは
「共通設定に戻す」で削除できます。親機に永続ストレージがある構成では設定を保存します。
子機は起動時に既定値を使用し、親機からの同期後に設定が反映されます。

入力モニターを開始するときに独立した通知下限を指定します。下限以上のキーが
ある間は約 50 ms ごとに現在の押し込み率を通知します。0% で全キー表示、
最後のキーを離すと消去通知を 1 回送ります。ブラウザーからの更新が止まると
最大約 10 秒で購読が失効します。通知は保存されません。

## 開発とテスト

別の回路では [hall_backend_api](include/cormoran/hall/backend.h) を実装した
デバイスを `sensor` に指定します。1 回の scan でローカル列順に 12 bit 値を返します。
SLEEP 信号の制御は [sleep_chain.c](src/sleep_chain.c) 内に閉じています。
[設計](DESIGN.md) と [テスト用 manifest](west/west-test-isolated.yml) も参照してください。

```sh
python3 -m unittest
west zmk-renode-test tests/renode --mode wired-split \
  --elf build/usb_wired_central/zephyr/zmk.elf \
  --peripheral-elf build/usb_wired_peripheral/zephyr/zmk.elf
west zmk-web-e2e --elf build/web_e2e/zephyr/zmk.elf -- npm --prefix web run e2e
```

テスト用ファームウェアには仮の校正値や検証専用のキー設定が含まれます。
実機用にはご自身のシールド、キーマップ、分割通信の設定を使ってください。
