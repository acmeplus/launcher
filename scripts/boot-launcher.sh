#!/bin/sh
# boot-launcher.sh - boot straight into the test launcher instead of ES.
#
# Runs ON a KNULLI device. KNULLI starts EmulationStation from
# /etc/init.d/S31emulationstation, which honours the system.es.atstartup
# setting (unset or non-zero = start), and S00bootcustom runs
# /boot/boot-custom.sh on its way up. So:
#
#   on       set system.es.atstartup=0 (S31 skips ES) and install a
#            boot-custom.sh that starts the launcher instead - and that
#            retires the rcS boot progressbar, which only exits when it
#            sees an emulationstation process and would otherwise keep
#            drawing over the launcher.
#   off      restore the setting and remove the hook (only if it is ours).
#   status   show both, plus whether the launcher is running.
#
# /boot is vfat, normally mounted read-only; the script remounts it to
# install/remove the hook and puts it back. The hook stays on the
# partition across reboots either way - S00bootcustom only reads it.
#
# The launcher is expected in /userdata/launcher-test (binary named
# "launcher"); override with LAUNCHER_DIR=/some/where.
#
# Usage from the host:
#   adb push scripts/boot-launcher.sh /userdata/launcher-test/
#   adb shell /userdata/launcher-test/boot-launcher.sh on
#   adb shell reboot            # now boots into the launcher
#   adb shell /userdata/launcher-test/boot-launcher.sh off && adb shell reboot
#
# If the launcher ever fails to come up, the device still boots to a
# console: reach it over adb/ssh and run "off" to get ES back.

APP="${LAUNCHER_DIR:-/userdata/launcher-test}"
HOOK=/boot/boot-custom.sh
MARKER="boot-launcher.sh"

show_status() {
    v="$(knulli-settings-get system.es.atstartup 2>/dev/null)"
    [ -n "$v" ] || v="<unset: ES starts>"
    echo "system.es.atstartup = $v"
    if [ -f "$HOOK" ] && grep -q "$MARKER" "$HOOK" 2>/dev/null; then
        echo "hook    = $HOOK (installed)"
    else
        echo "hook    = none"
    fi
    if pidof launcher >/dev/null 2>&1; then
        echo "launcher = running"
    else
        echo "launcher = not running"
    fi
}

case "$1" in
on)
    knulli-settings-set system.es.atstartup 0 || exit 1
    mount -o remount,rw /boot || exit 1
    cat > "$HOOK" <<EOF
#!/bin/sh
# Installed by $MARKER - start the test launcher instead of ES.
# S00bootcustom calls this with start/stop; it must not block the boot.
case "\$1" in
start)
    # Everything slow happens in a detached subshell: S00bootcustom
    # runs this hook synchronously, so the hook itself must return
    # immediately or the whole boot stalls.
    (
        LOG=/tmp/boot-hook.log
        echo "=== \$(date '+%F %T') hook ran (HOME=\$HOME)" >> \$LOG
        ls -ld "$APP" "$APP/launcher" >> \$LOG 2>&1
        # Same environment S31emulationstation gives ES: XDG_RUNTIME_DIR
        # matters for audio - the SDL2_mixer path (ALSA -> pipewire-alsa)
        # cannot find the daemon without it, Mix_OpenAudio fails, and the
        # music player never retries, so music would stay dead until the
        # launcher restarts. Plus the session bus.
        . /etc/profile.d/xdg.sh 2>/dev/null
        . /etc/profile.d/dbus.sh 2>/dev/null
        # rcS exports HOME=/; the launcher needs the KNULLI data dir.
        export HOME=/userdata/system
        # /userdata is NOT mounted yet when S00 runs (measured: the
        # dir appears ~7 s later); wait for it or the launcher check
        # below silently fails.
        i=0
        while [ ! -d "$APP" ] && [ \$i -lt 100 ]; do
            sleep 0.3; i=\$((i+1))
        done
        echo "=== \$(date '+%F %T') appdir wait done (i=\$i)" >> \$LOG
        # S00 runs before S06audio: wait for the pulse DEFAULT SINK -
        # the socket file appears before the sink exists, and opening
        # audio before that fails for good (see above).
        i=0
        while ! pactl -s unix:/var/run/pulse/native info 2>/dev/null | grep -q "^Default Sink: " && [ \$i -lt 100 ]; do
            sleep 0.3; i=\$((i+1))
        done
        echo "=== \$(date '+%F %T') sink wait done (i=\$i)" >> \$LOG
        # Retire the boot progressbar: it only exits when it sees an
        # emulationstation process - with ES disabled it would draw
        # over the launcher forever, and its SDL window fights the
        # launcher for the CRTC. It ignores SIGTERM (busybox killall
        # default), so -9. Kill and verify; a couple of quick retries
        # cover a late exec. Every second the bar lives is a second of
        # black screen before the launcher's first frame.
        i=0
        while [ \$i -lt 10 ]; do
            killall -9 progressbar progressbar_rk 2>/dev/null
            pidof progressbar >/dev/null 2>&1 || pidof progressbar_rk >/dev/null 2>&1 || break
            sleep 0.3
            i=\$((i+1))
        done
        if [ -x "$APP/launcher" ]; then
            setsid sh -c "cd '$APP' && LAUNCHER_DEBUG=1 exec ./launcher > '$APP/live.log' 2>&1" &
            echo "=== \$(date '+%F %T') launcher started" >> \$LOG
        else
            echo "=== \$(date '+%F %T') launcher missing/not executable" >> \$LOG
        fi
    ) &
    ;;
stop)
    killall launcher 2>/dev/null
    ;;
esac
exit 0
EOF
    mount -o remount,ro /boot 2>/dev/null
    echo "ES at boot: disabled. Hook installed at $HOOK."
    echo "Reboot to boot into $APP/launcher."
    ;;
off)
    knulli-settings-set system.es.atstartup 1 || exit 1
    if [ -f "$HOOK" ] && grep -q "$MARKER" "$HOOK" 2>/dev/null; then
        mount -o remount,rw /boot || exit 1
        rm -f "$HOOK"
        mount -o remount,ro /boot 2>/dev/null
        echo "Hook removed."
    fi
    echo "ES at boot: enabled. Reboot to get ES back."
    ;;
status)
    show_status
    ;;
*)
    echo "Usage: $0 {on|off|status}"
    exit 1
    ;;
esac