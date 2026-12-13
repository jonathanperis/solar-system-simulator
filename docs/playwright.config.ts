import { defineConfig } from '@playwright/test';

const headless = process.env.PLAYWRIGHT_HEADLESS !== undefined
  ? process.env.PLAYWRIGHT_HEADLESS !== 'false' && process.env.PLAYWRIGHT_HEADLESS !== '0'
  : Boolean(process.env.CI);

export default defineConfig({
  testDir: './browser-tests',
  timeout: 120000,
  expect: { timeout: 15000 },
  workers: process.env.CI ? 2 : 1,
  retries: process.env.CI ? 1 : 0,
  reporter: [['list']],
  use: {
    baseURL: 'http://127.0.0.1:4318',
    browserName: 'chromium',
    channel: process.env.PLAYWRIGHT_CHANNEL,
    headless,
    ignoreHTTPSErrors: false,
    launchOptions: { chromiumSandbox: true },
    screenshot: 'only-on-failure',
    trace: 'retain-on-failure',
    video: 'off'
  },
  webServer: {
    command: 'python3 ../tools/serve_site.py dist --port 4318 --test-fixtures',
    url: 'http://127.0.0.1:4318/solar-system-simulator/',
    reuseExistingServer: false
  }
});
