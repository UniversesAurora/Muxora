"""Prints how much of the Codex plan is used and when each window resets.

Needs the Codex CLI on PATH, signed in with a ChatGPT plan."""
import datetime
import json
import shutil
import subprocess
import threading

codex = shutil.which('codex')
if not codex:
    raise SystemExit('Codex CLI not found on PATH')
server = subprocess.Popen([codex, 'app-server'], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.DEVNULL, text=True, encoding='utf-8')
timer = threading.Timer(30, server.kill)
timer.start()


def send(message):
    server.stdin.write(json.dumps(message) + '\n')
    server.stdin.flush()


send({'id': 1, 'method': 'initialize', 'params': {'clientInfo': {'name': 'codex-usage', 'version': '1'}}})
reply = None
for line in server.stdout:
    message = json.loads(line)
    if message.get('id') == 1:
        send({'method': 'initialized'})
        send({'id': 2, 'method': 'account/rateLimits/read', 'params': None})
    elif message.get('id') == 2:
        reply = message
        break
timer.cancel()
server.kill()
if not reply or 'result' not in reply:
    raise SystemExit(f'Codex did not report its usage: {reply}')


def local(seconds):
    return datetime.datetime.fromtimestamp(seconds).strftime('%m-%d %H:%M')


limits = reply['result']['rateLimits']
for window in filter(None, (limits['primary'], limits['secondary'])):
    print(f"{window['windowDurationMins'] // 60} h window: {window['usedPercent']}% used, resets {local(window['resetsAt'])}")
for credit in (reply['result'].get('rateLimitResetCredits') or {}).get('credits', []):
    if credit['status'] == 'available':
        print(f"free reset available until {local(credit['expiresAt'])}")

