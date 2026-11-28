// Run after docker compose -p overworldcheck build. Requires Node 22+ and JDK 21.
import { execFileSync } from "node:child_process";
import {
  mkdirSync,
  mkdtempSync,
  readFileSync,
  writeFileSync,
  readdirSync,
  chmodSync,
} from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { randomUUID } from "node:crypto";
import assert from "node:assert/strict";
import { setTimeout as pause } from "node:timers/promises";
const dir = mkdtempSync(join(tmpdir(), "overworld-"));
const world = join(dir, "servers", "test");
mkdirSync(world, { recursive: true });
mkdirSync(join(dir, "backups"));
// Disposable bind mounts under the private test directory.
chmodSync(join(dir, "servers"), 0o777);
chmodSync(join(dir, "backups"), 0o777);
execFileSync("javac", ["--release", "21", "-d", dir, "tests/Fixture.java"]);
execFileSync("jar", [
  "--create",
  "--file",
  join(world, "server.jar"),
  "--main-class",
  "Fixture",
  "-C",
  dir,
  "Fixture.class",
]);
const admin = randomUUID(),
  friend = randomUUID();
const config = readFileSync("compose.yaml", "utf8")
  .replace(
    "  supervisor:\n",
    "  supervisor:\n    image: overworldcheck-supervisor\n",
  )
  .replace("  api:\n", "  api:\n    image: overworldcheck-api\n")
  .replace("8080:8080", "18081:8080")
  .replace("25565-25574:25565-25574", "35565-35574:25565-25574");
writeFileSync(join(dir, "compose.yaml"), config);
function compose(...args) {
  execFileSync(
    "docker",
    ["compose", "-p", "check" + admin.slice(0, 8), ...args],
    {
      cwd: dir,
      stdio: "inherit",
      env: {
        ...process.env,
        ADMIN_KEY: admin,
        FRIEND_KEY: friend,
        DB_PASSWORD: randomPassword,
      },
    },
  );
}
const randomPassword = randomUUID();
const url = "http://127.0.0.1:18081";
async function request(key = admin, path = "", body) {
  return fetch(url + "/api/servers" + path, {
    method: body === undefined ? "GET" : "POST",
    headers: {
      Authorization: "Bearer " + key,
      "Content-Type": "application/json",
    },
    body,
    signal: AbortSignal.timeout(3000),
  });
}
async function until(fn) {
  let last;
  for (let i = 0; i < 60; i++) {
    try {
      if (await fn()) return;
    } catch (e) {
      last = e;
    }
    await pause(250);
  }
  throw last || new Error("Timed out");
}
async function status() {
  return (await (await request()).json()).servers[0];
}
try {
  compose("up", "--no-build", "-d");
  await until(async () => (await request()).ok);
  assert.match(await (await fetch(url)).text(), /Overworld/);
  assert.equal((await request("bad")).status, 401);
  const data = JSON.stringify({ name: "test", heap: 512, port: 25565 });
  assert.equal((await request(friend, "", data)).status, 403);
  assert.equal((await request(admin, "", data)).status, 201);
  assert.equal((await request(friend, "/test/start", "")).status, 204);
  await until(async () => (await status()).state === "running");
  const pid = (await status()).pid;
  const times = [];
  for (let i = 0; i < 100; i++) {
    const start = performance.now();
    assert.equal((await status()).pid, pid);
    times.push(performance.now() - start);
  }
  times.sort((a, b) => a - b);
  console.log("100 sequential status queries (ms)", {
    median: times[49],
    p95: times[94],
  });
  assert.equal((await request(friend, "/test/send", "say hi")).status, 403);
  assert.equal((await request(admin, "/test/send", "say hi")).status, 204);
  const ws = new WebSocket(url.replace("http", "ws") + "/api/console/test");
  ws.onopen = () => ws.send(admin);
  let tail = "";
  ws.onmessage = (e) => (tail = e.data);
  await until(() => tail.includes("say hi") && tail.includes("--port 25565"));
  ws.close();
  compose("restart", "api");
  await until(async () => (await status()).pid === pid);
  assert.equal((await request(friend, "/test/stop", "")).status, 204);
  await until(async () => (await status()).state === "offline");
  assert.equal((await request(admin, "/test/backup", "")).status, 204);
  await until(async () => (await status()).state === "archived");
  assert.equal(readdirSync(join(dir, "backups")).length, 1);
  console.log(
    "Stack OK: role checks, Java, console, API restart, shutdown and archive",
  );
} catch (e) {
  compose("logs", "--tail", "12");
  throw e;
} finally {
  compose("down", "--volumes");
}
