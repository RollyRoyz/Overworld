#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/file.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

// Follow a Start click through receive() -> request() -> launch().
// Rust sends commands over a local socket. Java handles player connections.
#define COUNT 10
#define CLIENTS 64
#define TAIL 16384
// One slot per game port. A slot owns at most one child (Java or tar).
// The parent writes commands to in and reads combined stdout/stderr from out.
typedef struct {
  char name[33], log[TAIL];
  size_t len;
  int in, out, backup, phase, failed;
  pid_t pid;
  time_t deadline;
  time_t probe, empty_since, response_due;
} Server;
typedef struct {
  int fd;
  size_t len;
  char line[1024];
  time_t expires;
} Client;
static Server servers[COUNT];
static Client clients[CLIENTS];
static int queue, quitting;
static unsigned idle_seconds;
static void stop(Server *s);

// Only trust a server-thread response to a recent list command.
static void observe(Server *s, size_t end, time_t t) {
  size_t start = end;
  while (start && s->log[start - 1] != '\n')
    start--;
  if (end - start >= 512)
    return;
  char line[512];
  memcpy(line, s->log + start, end - start);
  line[end - start] = 0;
  char *msg = strstr(line, "[Server thread/INFO]: ");
  if (!msg)
    return;
  msg += strlen("[Server thread/INFO]: ");
  if (strstr(msg, " joined the game"))
    s->empty_since = 0;
  if (!s->response_due || s->response_due < t || strncmp(msg, "There are ", 10))
    return;
  s->response_due = 0;
  if (strncmp(msg, "There are 0 of a max of ", strlen("There are 0 of a max of "))) {
    s->empty_since = 0;
    return;
  }
  if (!s->empty_since)
    s->empty_since = t;
  if (t - s->empty_since >= idle_seconds)
    stop(s);
}

// The operator must preconfigure a delegated, limited cgroup per port.
static void join_group(const char *port) {
  const char *base = getenv("CGROUP_ROOT");
  if (!base || !*base)
    return;
  char path[4096];
  if (snprintf(path, sizeof path, "%s/%s/cgroup.procs", base, port) >=
      (int)sizeof path)
    _exit(1);
  int fd = open(path, O_WRONLY | O_CLOEXEC);
  if (fd < 0 || write(fd, "0", 1) != 1) {
    perror("cgroup assignment");
    _exit(1);
  }
  close(fd);
}

static time_t now(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec;
}
static void watch(int fd, int id) {
  struct epoll_event ev = {.events = EPOLLIN, .data.u32 = id};
  if (epoll_ctl(queue, EPOLL_CTL_ADD, fd, &ev)) {
    perror("epoll");
    exit(1);
  }
}
static void drain(Server *s) {
  // Keep reading even with no console viewers so a full pipe won't stall Java.
  // Limit work per event so a noisy server can't monopolize the event loop.
  char buf[4096];
  for (int i = 0; i < 16 && s->out >= 0; i++) {
    ssize_t n = read(s->out, buf, sizeof buf);
    if (n < 0)
      break;
    if (!n) {
      close(s->out);
      s->out = -1;
      break;
    }
    if (s->len + n > TAIL) {
      // Discard the oldest bytes to make room for the latest console output.
      size_t drop = s->len + n - TAIL;
      memmove(s->log, s->log + drop, s->len - drop);
      s->len -= drop;
    }
    memcpy(s->log + s->len, buf, n);
    if (idle_seconds && !s->phase && !s->backup)
      for (ssize_t j = 0; j < n; j++)
        if (buf[j] == '\n')
          observe(s, s->len + j, now());
    s->len += n;
  }
}
static int launch(Server *s, int slot, int heap, int backup) {
  // Create both pipes before fork so parent and child inherit both ends.
  // Each array holds [read end, write end].
  int input[2], output[2];
  if (pipe2(input, O_CLOEXEC))
    return -1;
  if (pipe2(output, O_CLOEXEC)) {
    close(input[0]);
    close(input[1]);
    return -1;
  }
  pid_t pid = fork();
  if (pid == 0) {
    // Child only. Undo the supervisor's signal settings before starting Java
    // or tar, so a later SIGTERM can reach the program normally.
    sigset_t empty;
    sigemptyset(&empty);
    sigprocmask(SIG_SETMASK, &empty, NULL);
    signal(SIGPIPE, SIG_DFL);
    // Wire stdin (0) to the command pipe and stdout/stderr (1, 2) to the
    // log pipe. These duplicates survive exec. O_CLOEXEC closes the originals.
    dup2(input[0], 0);
    dup2(output[1], 1);
    dup2(output[1], 2);
    char port[16], mem[32], path[256];
    if (backup) {
      snprintf(path, sizeof path, "../backups/%s-%ld.tar.gz", s->name,
               (long)time(NULL));
      int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
      if (fd < 0) {
        perror("backup");
        _exit(1);
      }
      // tar writes the archive to stdout. Keep stderr on the log pipe.
      dup2(fd, 1);
      execlp("tar", "tar", "-czf", "-", "--", s->name, NULL);
    } else {
      snprintf(port, sizeof port, "%d", 25565 + slot);
      join_group(port);
      snprintf(mem, sizeof mem, "-Xmx%dM", heap);
      // Only the child changes directory. Each JVM finds its own server.jar,
      // server.properties and world files relative to that directory.
      if (chdir(s->name)) {
        perror("world directory");
        _exit(1);
      }
      // Example command: java -Xmx2048M -jar server.jar --port 25565 nogui
      // execlp searches PATH for the first "java". The second is argv[0].
      // NULL ends the argument list. On success this same PID now runs the
      // JVM, which loads server.jar and starts Minecraft's network listener.
      execlp("java", "java", mem, "-jar", "server.jar", "--port", port, "nogui",
             NULL);
    }
    // Only a failed exec returns here. Report it through the log pipe.
    perror("exec");
    _exit(127);
  }
  // Parent side. Closing our copy of the output writer lets read() see EOF
  // when the child exits and closes the remaining writer.
  close(input[0]);
  close(output[1]);
  if (pid < 0) {
    close(input[1]);
    close(output[0]);
    return -1;
  }
  // Record the child immediately so a second START cannot launch a duplicate.
  // Minecraft may still be loading the world or may fail during startup.
  s->pid = pid;
  s->in = input[1];
  s->out = output[0];
  s->backup = backup;
  s->probe = now() + 1;
  s->empty_since = s->response_due = 0;
  s->phase = s->failed = s->len = 0;
  // Only the supervisor's pipe ends are nonblocking. One slow JVM must
  // leave the event loop free to handle other servers and API requests.
  fcntl(s->in, F_SETFL, O_NONBLOCK);
  fcntl(s->out, F_SETFL, O_NONBLOCK);
  watch(s->out, slot);
  return 0;
}
static void stop(Server *s) {
  // Give Minecraft time to save its world. The main loop checks the deadline
  // and escalates to SIGTERM, then SIGKILL, if the child is still alive.
  if (!s->pid || s->phase)
    return;
  if (!s->backup) {
    ssize_t sent;
    do {
      sent = write(s->in, "stop\n", 5);
    } while (sent < 0 && errno == EINTR);
    // Keep the shutdown deadline even if the JVM's console pipe is full or closed.
    if (sent != 5)
      fprintf(stderr, "%s: could not send stop command: %s\n", s->name,
              sent < 0 ? strerror(errno) : "short write");
  }
  s->phase = 1;
  s->deadline = now() + 60;
}
static void reap(void) {
  // Several exits can produce one SIGCHLD. Collect every exited child
  // without waiting for any JVM that is still running.
  int status;
  pid_t pid;
  while ((pid = waitpid(-1, &status, WNOHANG)) > 0)
    for (Server *s = servers; s < servers + COUNT; s++)
      if (s->pid == pid) {
        drain(s);
        if (s->out >= 0)
          close(s->out);
        close(s->in);
        s->out = -1;
        s->pid = 0;
        s->failed = !WIFEXITED(status) || WEXITSTATUS(status) != 0;
        fprintf(stderr, "%s pid=%d wait_status=%d\n", s->name, pid, status);
      }
}
static long rss(pid_t pid) {
  // statm's second field counts resident pages across the whole process.
  // Convert to KiB for the API. The JVM also uses memory outside its heap.
  if (!pid)
    return 0;
  char path[64];
  snprintf(path, sizeof path, "/proc/%d/statm", pid);
  FILE *f = fopen(path, "r");
  long pages = 0;
  if (f) {
    if (fscanf(f, "%*s %ld", &pages) != 1)
      pages = 0;
    fclose(f);
  }
  return pages * (sysconf(_SC_PAGESIZE) / 1024);
}
static const char *state(Server *s) {
  if (!s->pid)
    return s->failed ? "failed" : s->backup ? "archived" : "offline";
  return s->phase ? "stopping" : s->backup ? "archiving" : "running";
}
static void request(int fd, char *line) {
  char op[10], name[33], port[6], reply[128] = "OK\n";
  int pos = 0;
  if (sscanf(line, "%9s %32[a-z0-9_-] %5[0-9]%n", op, name, port, &pos) != 3 ||
      (line[pos] && line[pos] != ' '))
    goto invalid;
  // For example, START survival 25565 2048 selects slot 0 with a 2048 MiB heap.
  int i = atoi(port) - 25565;
  if (i < 0 || i >= COUNT)
    goto invalid;
  Server *s = &servers[i];
  if (*s->name && strcmp(s->name, name))
    goto invalid;
  strcpy(s->name, name);
  char *arg = line + pos;
  if (*arg)
    arg++;
  if (!strcmp(op, "STATUS")) {
    snprintf(reply, sizeof reply, "OK %s %d %ld\n", state(s), s->pid,
             rss(s->pid));
  } else if (!strcmp(op, "LOG")) {
    struct iovec v[] = {{"OK\n", 3}, {s->log, s->len}};
    struct msghdr msg = {.msg_iov = v, .msg_iovlen = 2};
    sendmsg(fd, &msg, 0);
    return;
  } else if (!strcmp(op, "START") || !strcmp(op, "BACKUP")) {
    int backup = !strcmp(op, "BACKUP");
    long heap = strtol(arg, NULL, 10);
    if (!backup &&
        (heap < 512 || heap > 8192 || strspn(arg, "0123456789") != strlen(arg)))
      goto invalid;
    if (s->pid || quitting)
      strcpy(reply, "ERR busy\n");
    else if (launch(s, i, heap, backup))
      strcpy(reply, "ERR spawn\n");
  } else if (!strcmp(op, "STOP") && s->pid && !s->backup)
    stop(s);
  else if (!strcmp(op, "SEND") && s->pid && !s->backup && !s->phase && *arg) {
    size_t n = strlen(arg);
    arg[n] = '\n';
    if (write(s->in, arg, n + 1) != (ssize_t)n + 1)
      strcpy(reply, "ERR pipe\n");
  } else {
  invalid:
    strcpy(reply, "ERR invalid request or state\n");
  }
  send(fd, reply, strlen(reply), 0);
}
static void receive(Client *c) {
  // A stream read may return only part of a command. Keep accumulating
  // bytes until the newline, then close after one reply so Rust sees EOF.
  ssize_t n = read(c->fd, c->line + c->len, sizeof c->line - c->len);
  if (n < 0 && errno == EAGAIN)
    return;
  if (n > 0) {
    c->len += n;
    char *end = memchr(c->line, '\n', c->len);
    if (!end && c->len < sizeof c->line)
      return;
    if (end) {
      *end = 0;
      request(c->fd, c->line);
    }
  }
  close(c->fd);
  c->fd = 0;
}
int main(int argc, char **argv) {
  const char *idle = getenv("IDLE_SECONDS");
  if (idle && *idle) {
    if (strspn(idle, "0123456789") != strlen(idle) || strlen(idle) > 6)
      return 2;
    idle_seconds = atoi(idle);
  }
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  if (argc != 2 || strlen(argv[1]) >= sizeof addr.sun_path)
    return 2;
  strcpy(addr.sun_path, argv[1]);
  umask(0077);
  int lock = open(".overworld.lock", O_CREAT | O_RDWR | O_CLOEXEC, 0600);
  if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB))
    return 1;
  // Block these signals so signalfd can deliver them through the same epoll
  // loop as console output and API traffic. Only that loop updates the slots.
  sigset_t mask;
  sigemptyset(&mask);
  sigaddset(&mask, SIGCHLD);
  sigaddset(&mask, SIGTERM);
  sigaddset(&mask, SIGINT);
  sigprocmask(SIG_BLOCK, &mask, NULL);
  signal(SIGPIPE, SIG_IGN);
  int sig = signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);
  int listener = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  unlink(argv[1]);
  if (bind(listener, (void *)&addr, sizeof addr) || listen(listener, 64)) {
    perror("listen");
    return 1;
  }
  queue = epoll_create1(EPOLL_CLOEXEC);
  // Event IDs index server pipes first, then API clients. The final two
  // IDs identify the listening socket and the signal descriptor.
  watch(listener, COUNT + CLIENTS);
  watch(sig, COUNT + CLIENTS + 1);
  for (int i = 0; i < COUNT; i++)
    servers[i].out = -1;
  for (;;) {
    struct epoll_event ev;
    // Wake at least every 250 ms even on a quiet host to check deadlines.
    if (epoll_wait(queue, &ev, 1, 250) > 0) {
      unsigned id = ev.data.u32;
      if (id < COUNT)
        drain(&servers[id]);
      else if (id < COUNT + CLIENTS)
        receive(&clients[id - COUNT]);
      else if (id == COUNT + CLIENTS) {
        int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
        if (fd >= 0) {
          int i = 0;
          while (i < CLIENTS && clients[i].fd)
            i++;
          if (i == CLIENTS)
            close(fd);
          else {
            clients[i] = (Client){.fd = fd, .expires = now() + 3};
            watch(fd, COUNT + i);
          }
        }
      } else {
        struct signalfd_siginfo info;
        while (read(sig, &info, sizeof info) > 0)
          if (info.ssi_signo != SIGCHLD)
            quitting = 1;
        reap();
      }
    }
    time_t t = now();
    for (Client *c = clients; c < clients + CLIENTS; c++)
      if (c->fd && c->expires <= t) {
        close(c->fd);
        c->fd = 0;
      }
    int live = 0;
    for (Server *s = servers; s < servers + COUNT; s++)
      if (s->pid) {
        live++;
        if (quitting)
          stop(s);
        if (idle_seconds && !s->backup && !s->phase && t >= s->probe) {
          // An unanswered list command breaks the streak of empty reports.
          if (s->response_due)
            s->empty_since = 0;
          unsigned period = idle_seconds < 30 ? idle_seconds : 30;
          if (write(s->in, "list\n", 5) == 5)
            s->response_due = t + (period < 5 ? period : 5);
          else
            s->empty_since = 0;
          s->probe = t + period;
        }
        if (s->phase && t >= s->deadline) {
          kill(s->pid, s->phase == 1 ? SIGTERM : SIGKILL);
          s->phase = 2;
          s->deadline = t + 10;
        }
      }
    if (quitting && !live)
      break;
  }
  unlink(argv[1]);
}
