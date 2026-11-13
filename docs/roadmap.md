# Overworld · 18-day development plan

These are planned milestones. Track completion with tests and release tags.

| Day | Goal | Acceptance check |
|---|---|---|
| 1 | Architecture | Document process and trust boundaries |
| 2 | Child registry | Launch two independent servers |
| 3 | Console pipes | Round-trip a command |
| 4 | Event loop | Keep draining logs with a stalled client |
| 5 | Reaping | Detect a crash and allow a restart |
| 6 | Unix sockets | Reject malformed and duplicate requests |
| 7 | Resources | Compare RSS with /proc and test cgroup limits |
| 8 | Rust API | Reconnect after an API restart |
| 9 | PostgreSQL | Persist registered servers |
| 10 | Lifecycle | Start and stop from HTTP |
| 11 | WebSocket | Reconnect and recover recent logs |
| 12 | Permissions | Reject unauthorized writes |
| 13 | Dashboard | Register and select a server |
| 14 | Metrics | Chart live RSS alongside console output |
| 15 | Maintenance | Restore a cold backup and test idle shutdown |
| 16 | Integration | Test two concurrent clients and failure paths |
| 17 | Deployment | Exercise Compose and systemd startup on Linux |
| 18 | Release | Record benchmarks, verify a real world save and publish release notes |

Release candidates follow days 7, 12, 15 and 18. Tag only after verifying the relevant checks.
