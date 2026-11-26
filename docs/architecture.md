# Design decisions

## Process ownership

The supervisor owns each child until waitpid returns. A single epoll loop serializes operations on ten port slots. signalfd turns blocked exit and shutdown signals into readable events. Pipes connect JVM input and output. The parent uses nonblocking descriptors and drains output even when no browser is open. A slow dashboard can miss log lines because only the most recent 16 KiB are retained.

A successful launch reports the JVM process state. Startup errors appear in the console. A stop request writes the Minecraft stop command, then allows 60 seconds before SIGTERM and another 10 before SIGKILL. Unexpected exits are visible as failed when the exit code is nonzero. Recovery is manual to avoid crash loops.

## State and access

The Rust API owns the HTTP interface, WebSocket snapshot stream and database pool. PostgreSQL enforces unique names and ports. Process state lives in the supervisor so API restarts do not interrupt play. PostgreSQL data and Minecraft world files need separate backups.

The browser keeps its key in React state until reload. HTTP uses a bearer token. WebSockets require the admin key in the first message. The API reads snapshots over the [local protocol](protocol.md) every 750 ms and sends changed snapshots. HTTP status polling occurs every two seconds. A display disconnect does not block the JVM.

## Trust boundary

This is a local single-operator setup with shared admin and friend roles. Friends have lifecycle access to every registered world. Admins also have console privileges. Only install trusted server code and mods. JVMs share the supervisor's account, filesystem and socket access. A compromised mod could affect other worlds. Never use this setup to host untrusted tenants. Keep the dashboard on loopback and use a private authenticated tunnel for remote access.

## Optional native Linux deployment

Build with make in supervisor, cargo build --release --locked in backend, and npm ci followed by npm run build in frontend. Install overworldd and overworld under /opt/overworld with frontend/dist copied to /opt/overworld/public. Use the two service templates under deploy with a dedicated overworld account. Give it writable /var/lib/overworld/servers and /var/lib/overworld/backups. Supply DATABASE_URL, ADMIN_KEY and optional FRIEND_KEY in a root-readable /etc/overworld/api.env. Provision PostgreSQL before starting the services.

For cgroup v2, a host operator can preconfigure a limited group per port and set CGROUP_ROOT in /etc/overworld/supervisor.env. The child writes 0 to CGROUP_ROOT/PORT/cgroup.procs before exec. The account needs delegated migration rights, including on the common ancestor. Missing permissions fail the launch. The supervisor never creates groups or sets their memory.max or cpu.max. Leave CGROUP_ROOT unset with standard Compose. Java heap size alone does not cap total RSS.
