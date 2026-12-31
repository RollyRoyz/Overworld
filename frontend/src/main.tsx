import { useEffect, useRef, useState, FormEvent } from "react";
import { createRoot } from "react-dom/client";
import {
  Box,
  Archive,
  Play,
  Square,
  LogOut,
  Plus,
  Terminal,
  Activity,
  ChevronRight,
  Server,
  ArrowRight,
} from "lucide-react";
import "./style.css";

type World = {
  name: string;
  port: number;
  heap: number;
  state: string;
  pid: number;
  rss: number;
};
type Data = { admin: boolean; servers: World[] };
function Brand() {
  return (
    <strong>
      <Box size={25} /> Overworld
    </strong>
  );
}
function App() {
  const [key, login] = useState("");
  const [data, set] = useState<Data>();
  const [error, warn] = useState("");
  const [name, select] = useState("");
  const [log, output] = useState("");
  const [history, samples] = useState<number[]>([]);
  const [busy, lock] = useState(false);
  const dialog = useRef<HTMLDialogElement>(null);
  const terminal = useRef<HTMLPreElement>(null);
  const world = data?.servers.find((w) => w.name === name) ?? data?.servers[0];
  const id = world?.name;
  async function request(url: string, token: string, body?: string) {
    // An empty string still selects POST for actions like Start and Stop.
    // Omitting the body selects GET for dashboard refreshes.
    const response = await fetch("/api/servers" + url, {
      method: body === undefined ? "GET" : "POST",
      headers: {
        Authorization: "Bearer " + token,
        "Content-Type": "application/json",
      },
      body,
    });
    if (!response.ok) throw Error(await response.text());
    return response;
  }
  async function refresh(token: string) {
    const next: Data = await (await request("", token)).json();
    set(next);
  }
  async function run(task: () => Promise<void>) {
    lock(true);
    warn("");
    try {
      await task();
    } catch (e) {
      warn(String(e));
    } finally {
      lock(false);
    }
  }
  useEffect(() => {
    if (!key) return;
    const timer = setInterval(
      () => refresh(key).catch((e) => warn(String(e))),
      2000,
    );
    return () => clearInterval(timer);
  }, [key]);
  useEffect(() => {
    samples([]);
    output("");
  }, [id]);
  useEffect(() => {
    // Keep the last 60 samples for this world. The API reports RSS in KiB
    // and the chart displays MiB.
    if (world) samples((h) => [...h.slice(-59), world.rss / 1024]);
  }, [world]);
  useEffect(() => {
    if (!id || !data?.admin) return;
    let stopped = false,
      ws: WebSocket,
      timer: number;
    function connect() {
      ws = new WebSocket(
        (location.protocol === "https:" ? "wss://" : "ws://") +
          location.host +
          "/api/console/" +
          id,
      );
      // Authenticate once per connection. Each message contains the whole
      // recent log, so replace the displayed text to avoid duplicate lines.
      ws.onopen = () => ws.send(key);
      ws.onmessage = (e) => output(e.data);
      ws.onclose = () => {
        if (!stopped) timer = window.setTimeout(connect, 2000);
      };
    }
    connect();
    return () => {
      // Switching worlds closes the old socket intentionally. Prevent its
      // close handler from reconnecting to the previous world's console.
      stopped = true;
      clearTimeout(timer);
      ws.close();
    };
  }, [id, key, data?.admin]);
  useEffect(() => {
    if (terminal.current)
      terminal.current.scrollTop = terminal.current.scrollHeight;
  }, [log]);
  function register(e: FormEvent<HTMLFormElement>) {
    e.preventDefault();
    const f = new FormData(e.currentTarget);
    const name = String(f.get("name"));
    run(async () => {
      await request(
        "",
        key,
        JSON.stringify({
          name,
          port: Number(f.get("port")),
          heap: Number(f.get("heap")),
        }),
      );
      dialog.current?.close();
      select(name);
      await refresh(key);
    });
  }
  // The Start button calls act("start"). Follow the POST to action() in
  // backend/src/main.rs, then rpc() in lib.rs and launch() in overworld.c.
  function act(op: string, text = "") {
    run(async () => {
      await request("/" + id + "/" + op, key, text);
      await refresh(key);
    });
  }
  const problem = error && <p role="alert">{error}</p>;
  if (!key)
    return (
      <main className="login">
        <form
          className="card"
          onSubmit={(e) => {
            e.preventDefault();
            const value = String(
              new FormData(e.currentTarget).get("key"),
            ).trim();
            run(async () => {
              await refresh(value);
              login(value);
            });
          }}
        >
          <Brand />
          <div className="land" />
          <h1>Server access</h1>
          <p>Enter your admin or friend key to continue.</p>
          <input
            type="password"
            placeholder="Access key"
            name="key"
            required
            autoComplete="current-password"
          />
          {problem}
          <button disabled={busy}>
            Open dashboard <ArrowRight />
          </button>
        </form>
      </main>
    );
  const running = world?.state === "running";
  const idle = ["offline", "archived", "failed"].includes(world?.state ?? "");
  const max = Math.max(1, ...history);
  return (
    <>
      <header>
        <Brand />
        <span>{data?.admin ? "Administrator" : "Friend"}</span>
        <button className="plain" onClick={() => location.reload()}>
          <LogOut /> Sign out
        </button>
      </header>
      <main className="layout">
        <aside>
          <label>Servers · {data?.servers.length}</label>
          {data?.servers.map((w) => (
            <button
              className={w === world ? "active" : "plain"}
              key={w.name}
              onClick={() => select(w.name)}
            >
              <Server />
              {w.name}
              <i className={w.state} />
            </button>
          ))}
          {data?.admin && (
            <button
              className="outline"
              onClick={() => {
                warn("");
                dialog.current?.showModal();
              }}
            >
              <Plus /> Register server
            </button>
          )}
        </aside>
        <section>
          {problem}
          {!world ? (
            <article className="card">
              <div className="land" />
              <h1>No servers yet</h1>
              <p>
                {data?.admin
                  ? "Prepare a server directory, then register it to get started."
                  : "Ask your admin to register the first server."}
              </p>
            </article>
          ) : (
            <>
              <label>Server overview</label>
              <div className="row">
                <h1>{id}</h1>
                <span className="badge">
                  <i className={world.state} />
                  {world.state}
                </span>
              </div>
              <div className="row">
                <button
                  disabled={busy || (!running && !idle)}
                  onClick={() => act(running ? "stop" : "start")}
                >
                  {running ? (
                    <>
                      <Square /> Stop server
                    </>
                  ) : (
                    <>
                      <Play /> Start server
                    </>
                  )}
                </button>
                {data?.admin && (
                  <button
                    disabled={busy || !idle}
                    className="outline"
                    title="Backups require a stopped server"
                    onClick={() => act("backup")}
                  >
                    <Archive /> Back up
                  </button>
                )}
              </div>
              <div className="stats">
                <article className="card">
                  <label>
                    <Activity /> Resident memory
                  </label>
                  <h2>{Math.round(world.rss / 1024)} MiB</h2>
                  <svg viewBox="0 0 240 44" preserveAspectRatio="none">
                    <polyline
                      fill="none"
                      stroke="currentColor"
                      strokeWidth="2"
                      points={history
                        .map(
                          (x, i) =>
                            240 -
                            (history.length - 1 - i) * 4 +
                            "," +
                            (42 - (40 * x) / max),
                        )
                        .join(" ")}
                    />
                  </svg>
                </article>
                <article className="card">
                  <label>Game port</label>
                  <h2>{world.port}</h2>
                  <p>PID {world.pid || "—"}</p>
                </article>
                <article className="card">
                  <label>Java heap limit</label>
                  <h2>{world.heap} MiB</h2>
                  <p>Java Edition</p>
                </article>
              </div>
              {data?.admin && (
                <article className="console">
                  <strong>
                    <Terminal /> Console
                  </strong>
                  <pre ref={terminal}>
                    {log || "Waiting for server output…"}
                  </pre>
                  <form
                    onSubmit={(e) => {
                      e.preventDefault();
                      act(
                        "send",
                        String(new FormData(e.currentTarget).get("cmd")),
                      );
                      e.currentTarget.reset();
                    }}
                  >
                    <ChevronRight />
                    <input
                      disabled={!running || busy}
                      name="cmd"
                      required
                      maxLength={900}
                      placeholder="Enter a server command"
                      autoComplete="off"
                    />
                  </form>
                </article>
              )}
            </>
          )}
        </section>
      </main>
      <dialog ref={dialog}>
        <form onSubmit={register}>
          <h2>Register server</h2>
          <p>Use an existing folder under servers/ containing server.jar.</p>
          <label>
            Folder name
            <input
              name="name"
              required
              pattern="[a-z0-9_\-]{1,32}"
              placeholder="survival"
            />
          </label>
          <label>
            Port
            <input
              type="number"
              name="port"
              min="25565"
              max="25574"
              required
              defaultValue="25565"
            />
          </label>
          <label>
            Heap limit (MiB)
            <input
              type="number"
              name="heap"
              min="512"
              max="8192"
              required
              defaultValue="2048"
            />
          </label>
          {problem}
          <div className="row">
            <button disabled={busy}>Register</button>
            <button
              type="button"
              className="plain"
              onClick={() => dialog.current?.close()}
            >
              Cancel
            </button>
          </div>
        </form>
      </dialog>
    </>
  );
}
createRoot(document.getElementById("root")!).render(<App />);
