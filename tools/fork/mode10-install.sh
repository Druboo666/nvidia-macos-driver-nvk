#!/bin/bash
# mode10-install.sh [install|uninstall]: builds tools/fork/mode10.swift and installs it for this user, with a
# LaunchAgent (local.mode10) that sets the 10-bit desktop at every login (`mode10 10 login`). No sudo needed.
#   install    build, copy to ~/Library/Application Support/mode10/mode10, load the agent
#   uninstall  unload the agent and remove the plist (the binary stays)
# Usually not needed any more: `mode10 10 save` once stores the 10-bit mode in macOS's display preferences, which then
# restore it at login. Keep the agent only if the desktop comes up 8-bit after a login.
# Log: ~/Library/Logs/mode10.log
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
DIR="$HOME/Library/Application Support/mode10"; PL="$HOME/Library/LaunchAgents/local.mode10.plist"; LOG="$HOME/Library/Logs/mode10.log"
case "${1:-install}" in
  install)
    mkdir -p "$DIR" "$HOME/Library/LaunchAgents" "$HOME/Library/Logs"
    xcrun swiftc -O -o "$DIR/mode10.new" "$HERE/mode10.swift"
    mv -f "$DIR/mode10.new" "$DIR/mode10"
    cat > "$PL" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>Label</key><string>local.mode10</string>
<key>ProgramArguments</key><array><string>$DIR/mode10</string><string>10</string><string>login</string></array>
<key>RunAtLoad</key><true/>
<key>LimitLoadToSessionType</key><string>Aqua</string>
<key>StandardOutPath</key><string>$LOG</string>
<key>StandardErrorPath</key><string>$LOG</string>
</dict></plist>
PLIST
    launchctl bootout "gui/$(id -u)/local.mode10" 2>/dev/null || true
    launchctl bootstrap "gui/$(id -u)" "$PL"
    echo "installed: $DIR/mode10 and $PL (runs at every login)"
    echo "store 10-bit for good instead: \"$DIR/mode10\" 10 save";;
  uninstall)
    launchctl bootout "gui/$(id -u)/local.mode10" 2>/dev/null || true
    rm -f "$PL"; echo "agent removed; the binary stays in $DIR";;
  *) echo "usage: $0 [install|uninstall]" >&2; exit 2;;
esac
