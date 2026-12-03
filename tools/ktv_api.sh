#!/bin/bash
# KTV HTTP API 验证/调用工具 - 在车机上跑(需 com.fenghuolun.ktv 已启动)
# 用法: sh ktv_api.sh <命令> [参数]
#   probe              探测服务 + token 自愈
#   state              播放状态
#   songs <关键词>     搜索曲库
#   hot                热门歌曲
#   queue              已点队列
#   order <歌名>       点歌(自动搜索匹配)
#   action <动作>      播放控制: next/pause/replay/vocal/original/...
#   audio <json>       音量/音调 PATCH,如 '{"musicVolume":80}'
#   logs [行数]        运行日志
set -e
export MSYS_NO_PATHCONV=1

HOST="${KTV_HOST:-127.0.0.1}"
PORT="${KTV_PORT:-8765}"
BASE="http://$HOST:$PORT"
TOKEN=""
CMD="${1:-probe}"
shift || true

# URL 编码(车机无 python；用 od 输出十六进制再逐字节加 %)
urlenc() {
  printf '%s' "$1" | od -An -tx1 -v | tr -d ' \n' | sed 's/../%&/g'
}

# 自动找监听端口(8765-8775)
find_port() {
  for p in $(seq 8765 8775); do
    if (echo > /dev/tcp/$HOST/$p) >/dev/null 2>&1; then echo $p; return; fi
  done
  echo ""
}

if [ -z "$PORT" ] || [ "$PORT" = "0" ]; then
  PORT=$(find_port)
  [ -n "$PORT" ] || { echo "KTV 服务未启动(8765-8775 都不可达)"; exit 1; }
  BASE="http://$HOST:$PORT"
fi

# 发请求;401 时从 body 里抠 token 重试一次
req() {
  local method="$1" path="$2" body="${3:-}"
  local args="-sS -w \nHTTP=%{http_code} -X $method"
  [ -n "$body" ] && args="$args -H Content-Type:application/json --data-binary $body"
  local url="$BASE$path"
  [ -n "$TOKEN" ] && url="$url${path#*\?}\&token=$TOKEN"
  # 首次试试带 token
  local resp
  resp=$(eval curl $args "\"$url\"") || true
  if echo "$resp" | grep -q '"UNAUTHORIZED"'; then
    TOKEN=$(echo "$resp" | grep -o '"token":"[^"]*"' | head -1 | cut -d'"' -f4)
    [ -n "$TOKEN" ] || { echo "401 但没拿到 token"; echo "$resp"; return 1; }
    local sep="?"; [[ "$path" == *"?"* ]] && sep="&"
    url="$BASE$path$sep token=$TOKEN"
    url="${url/ /}"
    resp=$(eval curl $args "\"$url\"") || true
  fi
  echo "$resp"
}

case "$CMD" in
  probe)
    echo "=== KTV 服务探测 $BASE ==="
    echo "--- 裸请求 state(触发 401 token 自愈) ---"
    req GET "/api/v1/state" | head -c 800
    echo ""
    echo "--- 带 token 重试 ---"
    req GET "/api/v1/state" | head -c 800
    echo ""
    echo "TOKEN=${TOKEN:0:12}..."
    ;;
  state)  req GET "/api/v1/state" ;;
  hot)    req GET "/api/v1/hot" ;;
  queue)  req GET "/api/v1/queue" ;;
  songs)
    q="${1:-}"
    [ -n "$q" ] || { echo "用法: songs <关键词>"; exit 1; }
    enc=$(urlenc "$q")
    req GET "/api/v1/songs?q=$enc&type=song&page=1&pageSize=10"
    ;;
  logs)
    n="${1:-100}"
    req GET "/api/v1/logs?n=$n"
    ;;
  order)
    name="${1:-}"
    [ -n "$name" ] || { echo "用法: order <歌名>"; exit 1; }
    enc=$(urlenc "$name")
    echo "--- 搜索: $name ---"
    result=$(req GET "/api/v1/songs?q=$enc&type=song&page=1&pageSize=5")
    echo "$result" | head -c 600
    echo ""
    # 抠第一个 songId：优先完全匹配歌名，否则取第一条
    id=$(printf '%s' "$result" | grep -o '"id":"[^"]*"' | head -1 | cut -d'"' -f4)
    [ -n "$id" ] || { echo "未找到歌曲: $name"; exit 1; }
    echo "--- 点歌 songId=$id ---"
    req POST "/api/v1/queue" "{\"songId\":\"$id\"}"
    ;;
  action)
    a="${1:-}"
    [ -n "$a" ] || { echo "用法: action <next|pause|replay|vocal|...>"; exit 1; }
    req POST "/api/v1/player/actions" "{\"action\":\"$a\"}"
    ;;
  audio)
    b="${1:-}"
    [ -n "$b" ] || { echo "用法: audio '<json>'"; exit 1; }
    req PATCH "/api/v1/player/audio" "$b"
    ;;
  *)
    echo "用法: sh ktv_api.sh {probe|state|songs|hot|queue|order|action|audio|logs}"
    ;;
esac
