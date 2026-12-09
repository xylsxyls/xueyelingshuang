#!/usr/bin/env bash
# 查询当前 Codex 登录账号的 ChatGPT 套餐、本期有效截止时间和自动续订状态。
# 用法：bash codex_subscription_time.sh（需要 Bash、Python 3.7+ 和已通过 ChatGPT 登录的 Codex）。
# 自动读取 ${CODEX_HOME:-~/.codex}/auth.json，向 chatgpt.com 查询当前订阅。查询失败时显示可用的缓存信息。
# 按北京时间显示带时区的时间，保留来源提供的精度。续订后，本期截止时间可能顺延。
# 可选：--json 输出 JSON；--auth-file 路径 仅离线检查指定的 Codex 登录缓存。
set -euo pipefail

for interpreter in python3 python; do
  if "$interpreter" -c 'import sys; sys.exit(sys.version_info < (3, 7))' >/dev/null 2>&1; then
    break
  fi
  interpreter=''
done
if [[ -z $interpreter ]]; then
  echo '需要 Python 3.7 或更高版本。' >&2
  exit 1
fi

"$interpreter" -X utf8 - "$@" <<'PY'
import argparse
import base64
import json
import os
import re
import sys
from datetime import date, datetime, timedelta, timezone
from http.client import HTTPException
from pathlib import Path
from urllib.error import HTTPError, URLError
from urllib.parse import urlencode
from urllib.request import HTTPRedirectHandler, Request, build_opener


def metadata(token):
    if isinstance(token, str):
        try:
            payload = token.split('.')[1]
            claims = json.loads(base64.urlsafe_b64decode(payload + '=' * (-len(payload) % 4)))
            if isinstance(claims, dict):
                info = claims.get('https://api.openai.com/auth')
                if isinstance(info, dict):
                    return info
        except (IndexError, ValueError, UnicodeError):
            pass
    return {}


def format_time(value):
    precision = 'seconds'
    try:
        if isinstance(value, str) and re.fullmatch(r'\d{4}-\d{2}-\d{2}', value):
            return {'date': date.fromisoformat(value).isoformat(), 'precision': 'date'}
        if isinstance(value, str) and re.fullmatch(r'\d{10,13}(?:\.\d+)?', value):
            value = float(value)
        if type(value) in (float, int):
            dt = datetime.fromtimestamp(value / 1000 if value >= 1e12 else value, timezone.utc)
        elif isinstance(value, str):
            match = re.fullmatch(
                r'\d{4}-\d\d-\d\d[T ]\d\d:\d\d(:\d\d(?:\.\d+)?)?(Z|[+-]\d\d:?\d\d)?', value
            )
            if not match:
                return None
            precision = 'seconds' if match.group(1) else 'minutes'
            # Python 3.7–3.10 接受六位小数和带冒号的时区偏移。
            iso = re.sub(r'\.([0-9]+)', lambda m: '.' + m[1][:6].ljust(6, '0'), value)
            iso = re.sub(r'([+-]\d\d)(\d\d)$', r'\1:\2', iso.replace('Z', '+00:00'))
            dt = datetime.fromisoformat(iso)
            if dt.tzinfo is None:
                return {'unspecified_zone': dt.isoformat(sep=' ', timespec=precision), 'precision': precision}
        else:
            return None
        if 2000 <= dt.year <= 2100:
            return {
                'precision': precision,
                'local': dt.astimezone().isoformat(sep=' ', timespec=precision),
                'utc': dt.astimezone(timezone.utc).isoformat(timespec=precision),
                'beijing': dt.astimezone(timezone(timedelta(hours=8))).isoformat(timespec=precision),
            }
    except (ValueError, OverflowError, OSError):
        pass
    return None


class NoRedirect(HTTPRedirectHandler):
    # 授权头仅用于下方这个固定的 HTTPS 地址。
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def read_subscription(access_token, account_id):
    if not all(isinstance(item, str) and item for item in (access_token, account_id)):
        return {}, '当前登录缓存缺少在线查询所需的 ChatGPT 账号信息。'
    url = 'https://chatgpt.com/backend-api/subscriptions?' + urlencode({'account_id': account_id})
    request = Request(url, headers={
        'Accept': 'application/json',
        'Authorization': 'Bearer ' + access_token,
        'ChatGPT-Account-ID': account_id,
        'User-Agent': 'codex-subscription-time/1.0',
    })
    try:
        with build_opener(NoRedirect()).open(request, timeout=12) as response:
            data = json.load(response)
        if isinstance(data, dict) and data and not data.get('error') and not data.get('detail'):
            return data, None
        return {}, '订阅服务没有返回可用的订阅记录。'
    except HTTPError as exc:
        return {}, f'在线查询失败（HTTP {exc.code}）。'
    except (OSError, HTTPException, URLError, ValueError):
        return {}, '在线查询失败，请检查网络连接和 Codex 登录状态。'


def first_time(record, *fields):
    for field in fields:
        value = format_time(record.get(field))
        if value:
            return value
    return None


def display(value):
    if 'beijing' in value:
        clock = value['beijing'].split('+', 1)[0].replace('T', ' ')
        return clock + '（北京时间）'
    if 'date' in value:
        return value['date'] + '（仅提供日期）'
    return value['unspecified_zone'] + '（来源未标注时区）'


parser = argparse.ArgumentParser(prog='bash codex_subscription_time.sh', description='直接运行即可查询当前 ChatGPT 订阅。')
parser.add_argument('--auth-file', type=Path, help='仅离线检查指定的 auth.json')
parser.add_argument('--json', action='store_true', help='输出 JSON')
args = parser.parse_args()
auth_file = args.auth_file or Path(os.environ.get('CODEX_HOME') or Path.home() / '.codex') / 'auth.json'
try:
    auth = json.loads(auth_file.read_text(encoding='utf-8-sig'))
    if not isinstance(auth, dict) or not isinstance(auth.get('tokens'), dict):
        raise ValueError
except (OSError, ValueError):
    sys.exit('无法读取 ChatGPT 登录信息，请先用当前用户在 Codex 中登录 ChatGPT。')

tokens = auth['tokens']
observations = []
plans = []
account_id = tokens.get('account_id')
for name in ('id_token', 'access_token'):
    info = metadata(tokens.get(name))
    account_id = account_id or info.get('chatgpt_account_id')
    if info.get('chatgpt_account_id') and info['chatgpt_account_id'] != account_id:
        continue
    plan = info.get('chatgpt_plan_type')
    if isinstance(plan, str) and plan not in plans:
        plans.append(plan)
    if 'chatgpt_subscription_active_until' in info:
        observations.append({
            'source': name,
            'subscription_end': format_time(info['chatgpt_subscription_active_until']),
            'last_checked': format_time(info.get('chatgpt_subscription_last_checked')),
        })

live, warning = {}, None
if args.auth_file is None:
    live, warning = read_subscription(tokens.get('access_token'), account_id)
live_end = first_time(live, 'active_until', 'subscription_active_until', 'subscription_end', 'expires_at')
period_end = first_time(live, 'current_period_end', 'billing_period_end', 'billing_cycle_end')
renewal = first_time(live, 'next_billing_at', 'next_renewal_at', 'renews_at', 'renewal_date')
will_renew = live.get('will_renew')
precision_rank = {'date': 0, 'minutes': 1, 'seconds': 2}
cached_ends = [row['subscription_end'] for row in observations if row['subscription_end']]
cache_details = [end for end in cached_ends if not live_end or
                 precision_rank[end['precision']] > precision_rank[live_end['precision']]]
if cache_details:
    warning = ' '.join(filter(None, [warning, '登录缓存中的截止时间可能已过时。']))
status = 'live_time_found' if live_end else 'cached_time_found' if cached_ends else 'subscription_time_unavailable'
if args.json:
    print(json.dumps({
        'status': status, 'plans': [live['plan_type']] if live.get('plan_type') else plans,
        'subscription_end': live_end, 'period_end': period_end, 'next_renewal': renewal,
        'will_renew': will_renew, 'observations': observations, 'warning': warning,
    }, ensure_ascii=False, indent=2))
else:
    if live.get('plan_type'):
        print('套餐：' + live['plan_type'])
    elif plans:
        print('套餐（登录缓存）：' + ', '.join(plans))
    if live_end:
        print('本期订阅有效至：' + display(live_end))
    elif not cache_details:
        print('本期订阅有效至：未提供')
    for end in dict.fromkeys(map(display, cache_details)):
        print('本期订阅有效至（登录缓存）：' + end)
    if type(will_renew) is bool:
        print('自动续订：' + ('已开启' if will_renew else '已关闭'))
    if period_end:
        print('账期结束：' + display(period_end))
    if renewal:
        print('下次续订：' + display(renewal))
    if warning:
        print(warning)
sys.exit(0 if live_end or cached_ends else 3)
PY
