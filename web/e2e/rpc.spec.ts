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
  await page.getByLabel("設定対象").selectOption("41");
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
  await page.getByRole("button", { name: "通知を開始" }).click();
  await page.getByRole("button", { name: "通知を停止" }).click();
  await expect(page.getByText("通知はオフです")).toBeVisible();
  await page.getByRole("button", { name: "生 ADC・校正" }).click();
  await page.getByLabel("設定対象").selectOption("1");
  await page.getByRole("button", { name: "生 ADC を離鍵値に採用" }).click();
  await expect(page.getByLabel("離鍵値を編集")).toHaveValue("1480");
  await page.getByLabel("底打ち値を編集").fill("2700");
  await page.getByRole("button", { name: "このキーを保存" }).click();
  await expect(page.getByText("校正値を保存しました")).toBeVisible();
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
