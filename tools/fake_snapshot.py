#!/usr/bin/env python3
"""Тестовый снимок Cline Monitor в COM-порт (WT32-SC01 Plus, USB-CDC).

Позволяет проверить NEEDS-карточки, пульсацию, сортировку и ленту WS2812
без запущенного сервера (Wi-Fi-снимки при этом должны быть неактивны).

Примеры:
    py tools/fake_snapshot.py --needs 1 --live 1 --done 1
    py tools/fake_snapshot.py --needs 1 --error 1 --interval 2 --seconds 30
    py tools/fake_snapshot.py --done 2 --ui '{"led":{"brightness":96,"mode":"sessions"}}'
"""

from __future__ import annotations

import argparse
import json
import sys
import time

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    print("Требуется pyserial: pip install -r host/requirements.txt",
          file=sys.stderr)
    raise SystemExit(2)


def find_port() -> str | None:
    """ESP32-S3 native USB Serial/JTAG (VID 0x303A, PID 0x1001)."""
    for info in list_ports.comports():
        if info.vid == 0x303A and info.pid == 0x1001:
            return info.device
    return None


def make_session(kind: str, index: int, now: str) -> dict:
    """kind: needs | live | stale | done | error | cancel."""
    session = {
        "session_id": f"fake-{kind}-{index}",
        "workspace_root": f"C:/workspace/fake{index}",
        "workspace_name": f"fake{index}",
        "model": "fake-model",
        "pid": 4000 + index,
        "total_tokens": 12000 + index * 300,
        "duration_seconds": 42.0 + index,
        "request_duration_seconds": 12.0 + index,
    }
    if kind == "needs":
        session.update({
            "status": "running",
            "effective_status": "running",
            "is_live": True,
            "action_mode": "act",
            "needs_user": True,
            "needs_text": "подтвердить запуск команды",
            "title": f"NEEDS тест {index}: агент ждёт подтверждения",
        })
    elif kind == "live":
        session.update({
            "status": "running",
            "effective_status": "running",
            "is_live": True,
            "action_mode": "act",
            "title": f"Активная задача {index}",
        })
    elif kind == "stale":
        session.update({
            "status": "running",
            "effective_status": "running",
            "is_live": False,
            "action_mode": "plan",
            "title": f"STALE задача {index}",
        })
    elif kind == "done":
        session.update({
            "status": "completed",
            "effective_status": "completed",
            "is_live": False,
            "action_mode": "act",
            "title": f"Завершённая задача {index}",
            "stop_reason": "completed",
            "stop_reason_text": "завершена",
            "ended_at": now,
        })
    elif kind == "cancel":
        session.update({
            "status": "cancelled",
            "effective_status": "cancelled",
            "is_live": False,
            "action_mode": "plan",
            "title": f"Отменённая задача {index}",
            "stop_reason": "cancelled",
            "stop_reason_text": "отменена",
            "ended_at": now,
        })
    else:  # error
        session.update({
            "status": "failed",
            "effective_status": "failed",
            "is_live": False,
            "action_mode": "act",
            "title": f"Ошибка задачи {index}",
            "stop_reason": "failed",
            "stop_reason_text": "ошибка",
            "ended_at": now,
        })
    return session


def make_git_payload(repo_count: int) -> dict:
    """Синтетический блок "git" для проверки экранов деревьев без сервера."""
    names = ["clineMonitor", "AIMonitor", "gitTree", "firmware", "MeasServer"]
    repos: list[dict] = []
    for index in range(max(0, min(5, repo_count))):
        rows = [
            {"h": "a1b2c3d", "s": "feat: деревья git на экране", "l": 0, "c": 0,
             "f": 1 | 2 | 4, "d": "20.12 сб · 3", "b": "HEAD",
             "g": [[0, 1, 0, 2, 0], [0, 1, 1, 2, 0]]},
            {"h": "b2c3d4e", "s": "Merge branch 'feature'", "l": 1, "c": 1,
             "f": 1, "b": "feature",
             "g": [[1, 0, 2, 1, 0], [2, 1, 2, 2, 1]]},
            {"h": "c3d4e5f", "s": "fix: вёрстка строк", "l": 0, "c": 0,
             "f": 0, "b": "main",
             "g": [[0, 0, 0, 1, 0], [2, 0, 2, 2, 1]]},
            {"h": "d4e5f60", "s": "docs: протокол блока git", "l": 1, "c": 1,
             "f": 4, "d": "19.12 пт · 3",
             "g": [[2, 0, 2, 1, 1], [2, 1, 2, 2, 0]]},
            {"h": "e5f6071", "s": "refactor: парсинг снимка", "l": 1, "c": 1,
             "f": 0, "b": "dev", "g": [[2, 0, 2, 2, 0]]},
            {"h": "f607182", "s": "chore: тесты дерева веток", "l": 0, "c": 2,
             "f": 0, "g": [[2, 0, 2, 1, 0]]},
            {"h": "0718293", "s": "initial commit", "l": 0, "c": 2,
             "f": 4, "d": "18.12 чт · 1", "g": [[0, 0, 0, 1, 2]]},
        ]
        repos.append({
            "name": names[index % len(names)],
            "total": 12 + index,
            "shown": len(rows),
            "lanes": 2,
            "rows": rows,
        })
    return {"depth_days": 14, "repos": repos}


def build_snapshot(args: argparse.Namespace) -> dict:
    now = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())
    active: list[dict] = []
    recent: list[dict] = []
    index = 1
    for kind, count, target in (
        ("needs", args.needs, active),
        ("live", args.live, active),
        ("stale", args.stale, active),
        ("done", args.done, recent),
        ("error", args.error, recent),
        ("cancel", args.cancel, recent),
    ):
        for _ in range(count):
            target.append(make_session(kind, index, now))
            index += 1
    snapshot = {
        "protocol": "cline-monitor",
        "version": 2,
        "generated_at": now,
        "host": "FAKE-PC",
        "port": 63536,
        "count": len(active),
        "live_count": sum(1 for s in active if s.get("is_live")),
        "recent_count": len(recent),
        "recent_window_seconds": 900,
        "superseded": [],
        "sessions": active,
        "recent": recent,
    }
    if args.ui:
        snapshot["ui"] = json.loads(args.ui)
    if getattr(args, "git", 0) > 0:
        snapshot["git"] = make_git_payload(args.git)
    return snapshot


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default=None, help="COM-порт (автоопределение)")
    parser.add_argument("--needs", type=int, default=0, help="NEEDS-сессий")
    parser.add_argument("--live", type=int, default=0, help="активных (act)")
    parser.add_argument("--stale", type=int, default=0, help="активных (stale/plan)")
    parser.add_argument("--done", type=int, default=0, help="завершённых")
    parser.add_argument("--error", type=int, default=0, help="с ошибкой")
    parser.add_argument("--cancel", type=int, default=0, help="отменённых")
    parser.add_argument("--ui", default=None,
                        help='JSON блока "ui", напр. {{"led":{{"brightness":96}}}}')
    parser.add_argument("--git", type=int, default=0,
                        help="репозиториев git в блоке \"git\" (0..5)")
    parser.add_argument("--interval", type=float, default=0.0,
                        help="период повторной отправки, с (0 — один раз)")
    parser.add_argument("--seconds", type=float, default=0.0,
                        help="сколько секунд повторять при --interval")
    args = parser.parse_args()

    port = args.port or find_port()
    if not port:
        print("ESP32-S3 USB Serial/JTAG не найден, укажите --port COMx",
              file=sys.stderr)
        return 1

    line = json.dumps(build_snapshot(args), ensure_ascii=False,
                      separators=(",", ":")).encode("utf-8") + b"\n"
    print(f"{port}: снимок {len(line)} байт")
    try:
        with serial.Serial(port, 115200, timeout=0.2, write_timeout=2) as conn:
            # DTR=True, RTS=False: иначе native USB-CDC перезагружает ESP32-S3.
            conn.dtr = True
            conn.rts = False
            time.sleep(0.6)
            started = time.monotonic()
            while True:
                conn.write(line)
                conn.flush()
                if args.interval <= 0:
                    break
                if args.seconds > 0 and time.monotonic() - started >= args.seconds:
                    break
                time.sleep(args.interval)
    except OSError as exc:
        print(f"ошибка порта: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
