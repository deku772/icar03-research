#!/vendor/bin/sh
# iCAR03 加固：只允许本机访问 vendor telnetd(:23)
# 用法：/oemdata/xbin/su -c "sh /oemdata/xbin/harden.sh"
/system/bin/iptables -C INPUT -p tcp --dport 23 ! -i lo -j DROP 2>/dev/null \
  || /system/bin/iptables -I INPUT -p tcp --dport 23 ! -i lo -j DROP
/system/bin/iptables -L INPUT -n -v --line-numbers | head -4
