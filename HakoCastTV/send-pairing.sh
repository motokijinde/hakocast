#!/bin/zsh
# この Mac の HakoCast Server の接続先を、adb でつないだ TV のアプリに送る。
# Mac でトークンを再発行したときに使う（アプリを入れ直す必要はない）。TV で「接続する」を選ぶと切り替わる
set -e
db="$HOME/Library/Application Support/HakoCast Server/hakocast.db"
id=$(sqlite3 -readonly "$db" "SELECT value FROM app_settings WHERE key = 'server_id'")
token=$(sqlite3 -readonly "$db" "SELECT value FROM app_settings WHERE key = 'token'")
port=$(defaults read io.github.motokijinde.hakocast.server port 2>/dev/null || echo 8777)
host=""
for i in {0..9}; do
    host=$(ipconfig getifaddr en$i 2>/dev/null) && [ -n "$host" ] && break
done
if [ -z "$id" ] || [ -z "$token" ] || [ -z "$host" ]; then
    echo "HakoCast Server の接続先を読み取れませんでした。" >&2
    exit 1
fi
# トークンは画面に表示しない
adb shell "am start -a android.intent.action.VIEW -d 'hakocast://pair?id=$id&host=$host&port=$port&token=$token'" >/dev/null
echo "TV に送りました。接続先が変わっていれば、TV に確認の画面が出るので「接続する」を選んでください。"
