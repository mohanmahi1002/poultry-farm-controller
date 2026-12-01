# Board commands (PuTTY). Run one at a time; redact keys before sharing output.

## 1. Discovery (from the commissioning guide)
```
uname -a
cat /etc/os-release
ls /dev/tty*
ls /dev/uio* /sys/class/gpio
ls /dev/watchdog* /dev/rtc*
df -h
free -m
busybox | head -3
wget --help 2>&1 | head -20
which curl sqlite3 python3 gcc
ls /lib/ld-linux-armhf.so.3
```
The agent needs `wget --header` and `--post-file` (or `curl`) with HTTPS. Check: `wget --help 2>&1 | grep -e post-file -e header`.

## 2. Copy files from your PC
Use WinSCP (SFTP/SCP, user `root`, board IP). Example target folders: `/tmp/` for the tarball, `/opt/poultry-package` for the rest.

## 3. Daemon
```
cd /tmp && sha256sum -c poultryd-<version>.tar.gz.sha256
tar xzf poultryd-<version>.tar.gz && cd poultryd-<version>
./install.sh --dry-run
./install.sh
vi /etc/poultryd/daemon.json        # replace every TODO_USER, then:
./install.sh
/etc/init.d/poultryd status
curl http://127.0.0.1:8080/api/health
```
Service control: `/etc/init.d/poultryd start | stop | restart | status | reload`.

## 4. Cloud agent
```
mkdir -p /etc/poultry && chmod 700 /etc/poultry
cp agent.conf.example /etc/poultry/agent.conf && chmod 600 /etc/poultry/agent.conf
vi /etc/poultry/agent.conf          # cloud_url and device_key
ls -l /etc/poultry/agent.conf       # must show -rw------- root
poultry-agent -v -1                 # one smoke-test cycle
```
BusyBox wget check against Google: `wget -S -O- --header 'Content-Type: application/json' --post-data='{"key":"x","action":"status"}' "<cloud_url>"` should show a `302` with a `Location:` header.

## 5. Update / rollback
```
/usr/local/sbin/poultryd-update.sh [<tag>]
/usr/local/sbin/poultryd-update.sh --rollback
```
Logs: `/var/log/poultryd-update.log`. Data and settings: `/var/lib/poultryd/`.
