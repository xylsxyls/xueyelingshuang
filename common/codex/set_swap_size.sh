#!/usr/bin/env bash
# 设置本机交换空间总量：8、16 或 32 GiB。需要 sudo，无需重启。
# 保留现有 /swap.img（8 GiB），通过 /swap-extra.img 提供剩余容量。
# 用法：sudo ./set_swap_size.sh 8|16|32
set -euo pipefail
export LC_ALL=C
export PATH=/usr/sbin:/usr/bin:/sbin:/bin

die() { printf '错误：%s\n' "$*" >&2; exit 1; }

if (( $# != 1 )); then
  printf '用法：sudo %s {8|16|32}\n' "$0" >&2
  exit 2
fi
case "$1" in
  8|16|32) target_gib=$1 ;;
  *) printf '只支持 8、16、32，表示交换空间的目标总量（GiB）。\n' >&2; exit 2 ;;
esac
(( EUID == 0 )) || die "请使用 sudo $0 $1，并在本机终端输入密码。"

for tool in awk cmp cp date df fallocate flock free mktemp mkswap mv rm stat swapon swapoff systemctl; do
  command -v "$tool" >/dev/null || die "缺少命令：$tool"
done

base_file=/swap.img
extra_file=/swap-extra.img
fstab_file=/etc/fstab
gib=$((1024 * 1024 * 1024))
extra_bytes=$(((target_gib - 8) * gib))
exec 9>/run/set-swap-size.lock
flock -n 9 || die '另一个扩缩容任务正在运行。'

[[ -f "$base_file" && ! -L "$base_file" ]] || die '找不到原有的 /swap.img 普通文件。'
[[ $(stat -c %s "$base_file") -eq $((8 * gib)) ]] || die '/swap.img 不是 8 GiB，停止操作。'
[[ -f "$fstab_file" && ! -L "$fstab_file" ]] || die '/etc/fstab 不是普通文件，停止操作。'
if [[ -e "$extra_file" || -L "$extra_file" ]]; then
  [[ -f "$extra_file" && ! -L "$extra_file" && $(stat -c %h "$extra_file") -eq 1 ]] || die '/swap-extra.img 不是独立的普通文件。'
fi

base_active=0
extra_was_active=0
active_names=$(swapon --show=NAME --noheadings --raw)
while IFS= read -r name; do
  case "$name" in
    "$base_file") base_active=1 ;;
    "$extra_file") extra_was_active=1 ;;
    '') ;;
    *) die "发现其他交换设备 $name，停止操作以免影响现有配置。" ;;
  esac
done <<< "$active_names"
(( base_active )) || die '/swap.img 当前未启用，停止操作。'
awk -v base="$base_file" -v extra="$extra_file" '
  /^[[:space:]]*#/ || NF == 0 { next }
  $3 == "swap" && $1 != base && $1 != extra { exit 1 }
  ($1 == base || $1 == extra) && $3 != "swap" { exit 1 }
' "$fstab_file" || die 'fstab 中存在其他交换配置，停止操作。'

stage_file=''
old_extra=''
fstab_temp=''
fstab_backup=''
installed_new=0
moved_old=0
disabled_extra=0
committed=0

is_active() {
  swapon --show=NAME --noheadings --raw | awk -v path="$1" '$0 == path { found=1 } END { exit !found }'
}

cleanup() {
  local status=$? can_restore=1
  trap - EXIT
  set +e
  if (( ! committed )); then
    if (( installed_new )); then
      if is_active "$extra_file"; then
        swapoff "$extra_file" || can_restore=0
      fi
      if (( can_restore )); then
        rm -f -- "$extra_file" || can_restore=0
      fi
    fi
    if (( can_restore && moved_old )) && [[ -f "$old_extra" ]]; then
      mv -fT -- "$old_extra" "$extra_file" || can_restore=0
    fi
    if (( ! moved_old )) && [[ -n "$old_extra" ]]; then
      rm -f -- "$old_extra"
    fi
    if (( can_restore && disabled_extra && extra_was_active )); then
      is_active "$extra_file" || swapon "$extra_file" || can_restore=0
    fi
    if (( ! can_restore )); then
      printf '自动恢复未完成，请检查 swapon --show；旧文件保留位置：%s\n' "${old_extra:-$extra_file}" >&2
    fi
  fi
  [[ -z "$stage_file" ]] || rm -f -- "$stage_file"
  [[ -z "$fstab_temp" ]] || rm -f -- "$fstab_temp"
  exit "$status"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

# 先生成新的开机配置；只有交换空间调整成功后才替换原配置。
fstab_temp=$(mktemp /etc/fstab.swap-size.XXXXXX)
cp --preserve=all -- "$fstab_file" "$fstab_temp"
awk -v base="$base_file" -v extra="$extra_file" -v size="$extra_bytes" '
  ($1 == base || $1 == extra) && $3 == "swap" { next }
  { print }
  END {
    print base "\tnone\tswap\tsw\t0\t0"
    if (size > 0) print extra "\tnone\tswap\tsw\t0\t0"
  }
' "$fstab_file" > "$fstab_temp"

needs_resize=1
if (( extra_bytes == 0 )); then
  [[ -e "$extra_file" ]] || needs_resize=0
elif (( extra_was_active )) && [[ $(stat -c %s "$extra_file") -eq "$extra_bytes" ]]; then
  needs_resize=0
fi

if (( needs_resize && extra_was_active )); then
  used_bytes=$(swapon --show=NAME,USED --bytes --noheadings --raw | awk -v path="$extra_file" '$1 == path { print $2 }')
  available_bytes=$(awk '/^MemAvailable:/ { printf "%.0f\n", $2 * 1024 }' /proc/meminfo)
  [[ "$used_bytes" =~ ^[0-9]+$ && "$available_bytes" =~ ^[0-9]+$ ]] || die '无法读取当前内存使用情况。'
  if (( used_bytes > 0 && available_bytes < used_bytes + gib )); then
    die '可用内存不足以安全停用附加交换文件，请先关闭一些程序后重试。'
  fi
fi

# 先分配完整的新文件，避免磁盘不足时影响正在使用的交换空间。
if (( needs_resize && extra_bytes > 0 )); then
  free_bytes=$(df -B1 --output=avail / | awk 'NR == 2 { print $1 }')
  [[ "$free_bytes" =~ ^[0-9]+$ ]] || die '无法读取磁盘剩余空间。'
  (( free_bytes >= extra_bytes + gib )) || die '磁盘空间不足：需要临时容纳新交换文件并保留 1 GiB 余量。'
  stage_file=$(mktemp /swap-extra.img.new.XXXXXX)
  fallocate -l "$extra_bytes" -- "$stage_file"
  mkswap "$stage_file"
fi

if (( needs_resize )) || ! cmp -s -- "$fstab_file" "$fstab_temp"; then
  fstab_backup=$(mktemp "/etc/fstab.before-swap-size.$(date +%Y%m%d-%H%M%S).XXXXXX")
  cp --preserve=all -- "$fstab_file" "$fstab_backup"
  printf '开机配置备份：%s\n' "$fstab_backup"
fi

if (( needs_resize )); then
  if (( extra_was_active )); then
    printf '正在停用附加交换文件，原有 8 GiB 交换文件保持启用……\n'
    swapoff "$extra_file"
    disabled_extra=1
  fi
  if (( extra_bytes > 0 )); then
    if [[ -e "$extra_file" ]]; then
      old_extra=$(mktemp /swap-extra.img.old.XXXXXX)
      mv -fT -- "$extra_file" "$old_extra"
      moved_old=1
    fi
    mv -fT -- "$stage_file" "$extra_file"
    stage_file=''
    installed_new=1
    swapon "$extra_file"
  fi
fi

if [[ -n "$fstab_backup" ]]; then
  cmp -s -- "$fstab_file" "$fstab_backup" || die 'fstab 被其他程序修改，停止写入并恢复原交换文件。'
  mv -fT -- "$fstab_temp" "$fstab_file"
  fstab_temp=''
fi
committed=1

# fstab 已移除附加文件后才能删除它，避免开机引用不存在的文件。
if (( extra_bytes == 0 )) && [[ -e "$extra_file" ]]; then
  rm -- "$extra_file"
fi
[[ -z "$old_extra" ]] || rm -f -- "$old_extra"
systemctl daemon-reload
swapon --show
free -h
printf '已设置为约 %s GiB，立即生效并在开机时自动启用。\n' "$target_gib"
