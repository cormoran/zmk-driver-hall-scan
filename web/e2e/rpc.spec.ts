import { test, expect } from "@playwright/test";

const shim = process.env.ZMK_WEB_E2E_SHIM_URL;

test("Studio reads, overrides and restores a Hall key", async ({
  page,
  request,
}) => {
  test.skip(!shim, "Run with west zmk-web-e2e");
  await page.addInitScript(await (await request.get(shim!)).text());
  await page.goto("/");
  await page.getByRole("button", { name: "USB で接続" }).click();
  await expect(
    page.getByText(process.env.ZMK_WEB_E2E_DEVICE_NAME || "Module Test")
  ).toBeVisible();
  await expect(page.getByLabel("標準閾値", { exact: true })).toHaveValue("25");
  const tuning = page.getByRole("button", {
    name: /入力補正・ラピッドトリガー/,
  });
  await tuning.click();
  const filter = page.getByLabel("ノイズフィルター");
  const previous = await filter.inputValue();
  const changed = previous === "1" ? "2" : "1";
  await filter.selectOption(changed);
  await page.getByRole("button", { name: "入力補正を反映" }).click();
  await expect(page.getByText("入力補正を反映しました")).toBeVisible();
  await page.getByLabel("設定対象").selectOption("41");
  await page.getByLabel("キー 41 だけ上書きする").check();
  await page.getByLabel("ラピッドトリガーを有効にする").check();
  const apply = page.getByRole("button", { name: "ラピッドトリガーを反映" });
  await apply.click();
  await expect(
    page.getByText("キー 41 のラピッドトリガーを設定しました")
  ).toBeVisible();
  await page.getByLabel("設定対象").selectOption("0");
  await expect(filter).toHaveValue(changed);
  await filter.selectOption(previous);
  await page.getByRole("button", { name: "入力補正を反映" }).click();
  await expect(page.getByText("入力補正を反映しました")).toBeVisible();
  await page.getByLabel("設定対象").selectOption("41");
  await expect(page.getByLabel("ラピッドトリガーを有効にする")).toBeChecked();
  await page.getByLabel("キー 41 だけ上書きする").uncheck();
  await apply.click();
  await expect(
    page.getByText("キー 41 のラピッドトリガーを共通設定に戻しました")
  ).toBeVisible();
  await tuning.click();
  await expect(page.getByText("共通設定を使用中")).toBeVisible();
  await page.getByLabel("磁気スイッチの極性").selectOption("2");
  await page.getByLabel("標準閾値を上書き").check();
  await page.getByLabel("標準閾値", { exact: true }).press("ArrowRight");
  await page.getByRole("button", { name: "個別に適用" }).click();
  await expect(page.getByText("設定を反映しました")).toBeVisible();
  await page.getByLabel("設定対象").selectOption("0");
  await expect(page.getByLabel("標準閾値", { exact: true })).toHaveValue("25");
  await page.getByLabel("設定対象").selectOption("41");
  await expect(page.getByLabel("標準閾値", { exact: true })).toHaveValue("26");
  await expect(page.getByLabel("磁気スイッチの極性")).toHaveValue("2");
  await page.getByRole("button", { name: "共通設定に戻す" }).click();
  await expect(page.getByLabel("標準閾値", { exact: true })).toHaveValue("25");
  await expect(page.getByLabel("磁気スイッチの極性")).toHaveValue("0");
  await page.getByLabel("通知間隔").selectOption("100");
  await page.getByRole("button", { name: "通知を開始" }).click();
  await page.getByRole("button", { name: "通知を停止" }).click();
  await expect(page.getByText("通知はオフです")).toBeVisible();
  await page.getByRole("button", { name: "生 ADC・校正" }).click();
  await page.getByLabel("設定対象").selectOption("1");
  await expect(page.getByText("1475", { exact: true })).toBeVisible();
  await page.getByRole("button", { name: "生 ADC を離鍵値に採用" }).click();
  await expect(page.getByLabel("離鍵値を編集")).toHaveValue("1480");
  await page.getByLabel("底打ち値を編集").fill("2700");
  await page.getByRole("button", { name: "このキーを保存" }).click();
  await expect(page.getByText("校正値を保存しました")).toBeVisible();
  await expect(page.getByLabel("底打ち値を編集")).toHaveValue("2696");
  await page.getByRole("button", { name: "親機の校正を元に戻す" }).click();
  await expect(page.getByLabel("離鍵値を編集")).toHaveValue("1000");
  await page.getByRole("button", { name: "親機の校正をやり直す" }).click();
  await expect(page.getByLabel("底打ち値を編集")).toHaveValue("2696");
  const download = page.waitForEvent("download");
  await page.getByRole("button", { name: "親機をエクスポート" }).click();
  const backup = await (await download).path();
  await page.getByRole("button", { name: "このキーをリセット" }).click();
  await page.getByRole("button", { name: "初期値に戻す" }).click();
  await expect(page.getByLabel("離鍵値を編集")).toHaveValue("1000");
  await page.getByLabel("親機をインポート").setInputFiles(backup);
  await page.getByRole("button", { name: "復元を実行" }).click();
  await expect(page.getByLabel("底打ち値を編集")).toHaveValue("2696");
  await page.getByRole("button", { name: "ADC 表示を終了" }).click();
});

test("Android Chrome uses WebUSB once and reads Hall settings", async ({
  page,
  request,
}) => {
  test.skip(!shim, "Run with west zmk-web-e2e");
  // Run both shims in order, before React mounts. Bridge USB bulk transfers
  // to the same Renode UART as the desktop Web Serial test.
  const relay = await (await request.get(shim!)).text();
  await page.addInitScript(
    relay +
      `\n;(() => {
    const serial = navigator.serial;
    Object.defineProperty(navigator, "userAgent", {value:"Android Chrome/140"});
    Object.defineProperty(navigator, "serial", {value: {
      getPorts() {throw Error("Unexpected auto-connect");},
      requestPort() {throw Error("Unexpected Web Serial");}
    }});
    let port, reader, writer;
    window.usbCounts = {pick:0, writes:0, closes:0};
    const device = {
      configuration:{interfaces:[{interfaceNumber:2, alternates:[{
        interfaceClass:10,alternateSetting:0,endpoints:["in","out"].map(direction => ({
          type:"bulk",direction,packetSize:64,endpointNumber:1
        }))
      }]}]},
      async open(){
        port = await serial.requestPort({});
        await port.open({baudRate:12500});
        reader = port.readable.getReader();
        writer = port.writable.getWriter();
        this.opened = true;
      },
      async claimInterface(){}, async releaseInterface(){},
      async transferIn(){
        const {value,done} = await reader.read();
        if(done) throw Error("Disconnected");
        return {status:"ok", data:new DataView(value.buffer,value.byteOffset,value.byteLength)};
      },
      async transferOut(id,bytes){
        window.usbCounts.writes++;
        await writer.write(bytes);
        return {status:"ok",bytesWritten:bytes.length};
      },
      async close(){
        await port.close();
        this.opened=false;
        window.usbCounts.closes++;
      }
    };
    Object.defineProperty(navigator, "usb", {value:{async requestDevice(){
      window.usbCounts.pick++;
      return device;
    }}});
  })();`
  );
  let navigations = 0;
  page.on("framenavigated", (frame) => {
    if (frame === page.mainFrame()) navigations++;
  });
  await page.goto("/");
  const counts = () =>
    page.evaluate(
      () =>
        (
          globalThis as typeof globalThis & {
            usbCounts: { pick: number; writes: number; closes: number };
          }
        ).usbCounts
    );
  expect((await counts()).pick).toBe(0);
  await page.getByRole("button", { name: "USB で接続" }).click();
  await expect(page.getByLabel("標準閾値", { exact: true })).toHaveValue("25");
  await expect.poll(async () => (await counts()).writes).toBeGreaterThan(0);
  await page.waitForTimeout(1000);
  const initial = await counts();
  expect(initial.pick).toBe(1);
  await page.waitForTimeout(1000);
  expect(await counts()).toEqual(initial);
  expect(navigations).toBe(1);
  await page.getByRole("button", { name: "切断" }).click();
  await expect.poll(async () => (await counts()).closes).toBe(1);
});
