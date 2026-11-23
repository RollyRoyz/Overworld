import os, socket, subprocess, tempfile, time, tarfile
from pathlib import Path

def connect():
    client = socket.socket(socket.AF_UNIX)
    client.settimeout(2)
    client.connect(str(root/'control'))
    return client

def call(line):
    with connect() as client:
        client.sendall((line+'\n').encode())
        return client.makefile('rb').read().decode()

def until(line, expected):
    for _ in range(150):
        result = call(line)
        if expected in result:
            return result
        time.sleep(.02)
    raise AssertionError((line, expected, result[-200:]))

with tempfile.TemporaryDirectory() as d:
    root = Path(d)
    worlds = root/'servers'
    (root/'backups').mkdir()
    (worlds/'a').mkdir(parents=True)
    (worlds/'b').mkdir()
    (worlds/'a'/'test.txt').write_text('saved')
    java = root/'java'
    java.write_text("""#!/bin/sh
echo ready
while read -r cmd; do
 case "$cmd" in
 list) echo "[Server thread/INFO]: There are 0 of a max of 20 players online:" ;;
 stop) exit 0 ;;
 crash) exit 42 ;;
 flood) yes X | head -c 1000000; echo done ;;
 *) echo "$cmd" ;;
 esac
done
""")
    java.chmod(0o755)
    proc = subprocess.Popen([str(Path('overworldd').resolve()),str(root/'control')],
        cwd=worlds,env=dict(os.environ,PATH=d+':'+os.environ['PATH']))
    try:
        for _ in range(100):
            if (root/'control').exists(): break
            time.sleep(.02)
        assert call('START ../a 25565 512').startswith('ERR')
        with connect() as slow:
            slow.sendall(b'ST')
            assert call('START a 25565 512')=='OK\n'
            assert call('START a 25565 512').startswith('ERR')
            assert call('START b 25566 512')=='OK\n'
            assert call('BACKUP a 25565').startswith('ERR')
            call('SEND a 25565 flood')
            assert len(until('LOG a 25565','done'))<=16387
        call('SEND b 25566 say hello')
        until('LOG b 25566','say hello')
        call('SEND b 25566 crash')
        until('STATUS b 25566','failed')
        assert call('START b 25566 512')=='OK\n'
        call('STOP a 25565')
        until('STATUS a 25565','offline')
        assert call('BACKUP a 25565')=='OK\n'
        until('STATUS a 25565','archived')
        with tarfile.open(next((root/'backups').glob('*.tar.gz'))) as archive:
            assert archive.extractfile('a/test.txt').read()==b'saved'
    finally:
        proc.terminate()
        assert proc.wait(5)==0
    print('Lifecycle, stalled client, log flood, crash, restart and backup passed')
    for settings, expected in [({'IDLE_SECONDS':'1'},'offline'),
                               ({'CGROUP_ROOT':str(root/'missing')},'failed')]:
        proc = subprocess.Popen([str(Path('overworldd').resolve()),str(root/'control')],
            cwd=worlds,env=dict(os.environ,PATH=d+':'+os.environ['PATH'],**settings))
        try:
            for _ in range(100):
                if (root/'control').exists(): break
                time.sleep(.02)
            assert call('START a 25565 512')=='OK\n'
            until('STATUS a 25565',expected)
        finally:
            proc.terminate()
            assert proc.wait(5)==0
    print('Idle shutdown and missing cgroup rejection passed')
