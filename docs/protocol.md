# Local control protocol

The API opens one Unix stream connection per request. It sends one LF-terminated line under 1024 bytes, then reads until EOF. Each request begins with VERB NAME PORT. The port selects one of ten slots from 25565 through 25574. Names match [a-z0-9_-]{1,32}.

- START adds a heap size in MiB (512–8192). The operator supplies NAME/server.jar and the world directory under the supervisor working directory.
- STOP sends the console stop command and schedules escalation.
- SEND adds a single console line.
- STATUS returns OK STATE PID RSS_KiB followed by LF.
- LOG returns OK followed by LF and up to 16 KiB of recent combined output.
- BACKUP archives a stopped directory. While archiving, START is rejected.

Mutations return OK or ERR followed by a reason. START acknowledges launch, not game readiness. A single event loop serializes transitions. A short or truncated response is a transport failure. Keep the socket private to the service account. The API checks roles and resolves names through PostgreSQL before calling the daemon.
