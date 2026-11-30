# Overworld

A local Minecraft Java Edition server manager built with C, Rust, PostgreSQL and React. The Linux supervisor owns the JVMs, so restarting the dashboard API does not kick players off.

**Development build.** Tested with a Java console fixture. A real Minecraft server, multiplayer session and world restore still need validation.

## Run on Windows

Start Docker Desktop with Linux containers. In PowerShell, from this folder, run:

```powershell
.\setup.ps1
```

The script creates servers/, backups/ and a private-to-the-project .env on first run. Keep the file out of version control and shared folders. OneDrive can sync files even when Git ignores them. Open [the dashboard](http://127.0.0.1:8080) and paste the ADMIN_KEY value from .env. FRIEND_KEY gives all-world start and stop permissions plus status access. Restart Compose after changing keys. Changing DB_PASSWORD alone does not rotate an existing database password.

1. Prepare a copy of a trusted Java 21 compatible server under servers/survival/ with its launchable JAR named server.jar. Use a new world or a copy of an offline world. Keep the original backup.
2. Review the Minecraft EULA yourself and complete the server's required first-run setup if you agree. Overworld never accepts it for you.
3. Click **Register server**. Enter survival, port 25565 and a heap limit in MiB. Registration records metadata only. The directory and JAR must already exist.
4. Click **Start server**. Watch the console for startup completion. Running means a process exists. Connect locally to 127.0.0.1:25565 with a matching client.
5. Stop the server and wait until offline before clicking **Back up**. Check the archived state and validate the resulting backups/*.tar.gz before relying on it. A failed job can leave an incomplete file. To restore, extract a verified archive into a separate staging directory and swap in the saved directory while the server is stopped.

The launcher supports ten ports from 25565 through 25574 and individual Java heap limits of 512–8192 MiB. It assumes java -jar server.jar --port PORT nogui. Custom modpack startup scripts are outside this build. The dashboard and game ports bind to loopback. Friends on other machines need a separately configured private connection. See the [trust boundary](docs/architecture.md) before arranging access.

Optional idle shutdown uses IDLE_SECONDS in .env (0 disables it). The supervisor sends list at intervals up to 30 seconds and looks for English vanilla-style empty-player responses on the server thread. Missing or unexpected output can prevent shutdown. Validate with your server before enabling it.

## Operations

```sh
docker compose ps
docker compose logs --tail 100 supervisor
docker compose restart api
docker compose down
```

Stop worlds from the dashboard first. Compose preserves the database volume on normal shutdown. Back up PostgreSQL separately. Avoid removing the registry volume unless you intend to erase registrations.

## Tests and measurements

- Linux with GCC, make and Python 3 — run `make -C supervisor test`.
- Rust — run `cargo test --locked --manifest-path backend/Cargo.toml`.
- Frontend — run `npm ci --prefix frontend` then `npm run build --prefix frontend`.
- Full stack with .env, Docker Compose, JDK 21 and Node 22+ — run `docker compose -p overworldcheck build` then `node tests/stack.mjs`. Reserve local ports 18081 and 35565–35574. The test creates temporary directories and an isolated Compose project with disposable volumes.

One local Windows Docker Desktop run with a debug Rust binary and a single Java fixture measured **14.2 ms median and 16.4 ms p95** over 100 sequential authenticated HTTP registry reads, including PostgreSQL and supervisor status. This measures local management latency only. The test also checks role boundaries, WebSocket output, JVM identity across API restart, graceful stop and cold archival.

[Architecture](docs/architecture.md) · [IPC specification](docs/protocol.md) · [18-day roadmap](docs/roadmap.md)
