#!/usr/bin/env python3
"""Мост: Cline Session Monitor (TCP JSON) -> USB-CDC (WT32-SC01 Plus).

Читает закреплённый TCP-порт из настроек Cline Monitor, забирает снимок
активных сессий (одна JSON-строка) и отправляет его в COM-порт ESP32-S3.
"""

from __future__ import annotations

import argparse
import json
import os
import socket
import sys
import time
from pathlib import Path

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    print(
        "Требуется pyserial: pip install -r host/requirements.txt",
        file=sys.stderr,
    )
    raise SystemExit(2)

DEFAULT_HOST = "127.0.0.1"
DEFAULT_BAUD = 115200
DEFAULT_INTERVAL = 2.0
# Согласовано с MAX_LINE_BYTES прошивки (32768) — запас под блок "git".
MAX_PAYLOAD_BYTES = 32000


def settings_path() -> Path:
    base = os.environ.get("APPDATA")
    root = Path(base) if base else Path.home() / "AppData" / "Roaming"
    return root / "ClineSessionMonitor" / "settings.json"


def pinned_port() -> int:
    """Закреплённый порт TCP-сервера из настроек Cline Monitor."""
    try:
        data = json.loads(settings_path().read_text(encoding="utf-8"))
        port = int(data.get("tcp_port", 0))
    except (OSError, ValueError, TypeError):
        return 0
    return port if 0 < port <= 65535 else 0


def serial_candidates() -> list[tuple[int, str, str]]:
    """Возвращает (score, device, description) по убыванию приоритета."""
    candidates: list[tuple[int, str, str]] = []
    for info in list_ports.comports():
        text = " ".join(
            filter(
                None,
                [
                    info.description,
                    info.manufacturer,
                    info.product,
                    info.hwid,
                ],
            )
        ).lower()
        score = 0
        if info.vid == 0x303A and info.pid == 0x1001:
            score += 100  # ESP32-S3 native USB Serial/JTAG
        elif info.vid == 0x303A:
            score += 80
        if "jtag" in text or "serial debug" in text:
            score += 40
        if "cdc" in text or "usb serial" in text:
            score += 20
        if info.vid == 0x1A86 and info.pid == 0x7523:
            score += 30  # CH340 (если плата идёт через него)
        if "wch-link" in text or "bluetooth" in text:
            score -= 200
        if score > 0:
            candidates.append(
                (score, info.device, info.description or "serial")
            )
    candidates.sort(key=lambda item: (-item[0], item[1]))
    return candidates


def detect_serial_port() -> tuple[str, str] | None:
    candidates = serial_candidates()
    if not candidates:
        return None
    _, device, description = candidates[0]
    return device, description


def print_ports() -> None:
    ports = list(list_ports.comports())
    if not ports:
        print("Последовательные порты не найдены.")
        return
    print("Доступные последовательные порты:")
    for info in ports:
        print(
            f"  {info.device:<10} {info.description or '-'} "
            f"[{info.hwid}]"
        )


def fetch_snapshot(host: str, port: int, timeout: float = 3.0) -> str:
    """Одно TCP-подключение = один JSON-снимок (строка с \\n)."""
    with socket.create_connection((host, port), timeout=timeout) as conn:
        conn.settimeout(timeout)
        buffer = bytearray()
        while not buffer.endswith(b"\n"):
            chunk = conn.recv(65536)
            if not chunk:
                break
            buffer.extend(chunk)
            if len(buffer) > MAX_PAYLOAD_BYTES * 2:
                raise ValueError("ответ TCP слишком большой")
    if not buffer:
        raise ValueError("пустой ответ TCP")
    text = bytes(buffer).decode("utf-8").strip()
    json.loads(text)  # проверка, что это действительно JSON
    return text


def open_serial(port: str, baud: int) -> serial.Serial:
    connection = serial.Serial()
    connection.port = port
    connection.baudrate = baud
    connection.timeout = 0.2
    connection.write_timeout = 2.0
    # DTR=True оставляет native USB-CDC в рабочем состоянии; DTR=False
    # перезагружает ESP32-S3 и первый JSON теряется.
    connection.dtr = True
    connection.rts = False
    connection.open()
    # Дать USB-CDC устройству «увидеть» хост перед первой записью.
    time.sleep(0.6)
    connection.reset_input_buffer()
    return connection


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Мост Cline Monitor TCP -> USB-CDC (WT32-SC01 Plus)"
    )
    parser.add_argument("--host", default=DEFAULT_HOST)
    parser.add_argument(
        "--tcp-port",
        type=int,
        default=None,
        help="TCP-порт Cline Monitor (по умолчанию из настроек)",
    )
    parser.add_argument(
        "--port",
        default=None,
        help="COM-порт устройства (например COM7). "
        "Без параметра — автоопределение ESP32-S3",
    )
    parser.add_argument("--baud", type=int, default=DEFAULT_BAUD)
    parser.add_argument(
        "--interval",
        type=float,
        default=DEFAULT_INTERVAL,
        help="Период опроса TCP, секунды (по умолчанию 2)",
    )
    parser.add_argument(
        "--once", action="store_true", help="Отправить один снимок и выйти"
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="Печатать JSON в stdout вместо отправки в порт",
    )
    parser.add_argument(
        "--print-device",
        action="store_true",
        help="Печатать строки, которые устройство отправляет обратно",
    )
    parser.add_argument(
        "--quiet",
        action="store_true",
        help="Не печатать периодические сообщения (для фонового запуска)",
    )
    parser.add_argument(
        "--list", action="store_true", help="Показать COM-порты и выйти"
    )
    args = parser.parse_args(argv)

    if args.quiet:
        sys.stdout = open(os.devnull, "w", encoding="utf-8")

    if args.list:
        print_ports()
        return 0
    if args.interval <= 0:
        parser.error("--interval должен быть больше 0")

    tcp_port = args.tcp_port if args.tcp_port is not None else pinned_port()
    if not 1 <= tcp_port <= 65535:
        print(
            "Не найден закреплённый TCP-порт в "
            f"{settings_path()}. Запустите Cline Monitor "
            "или укажите --tcp-port.",
            file=sys.stderr,
        )
        return 1

    device = ""
    description = ""
    if not args.dry_run:
        if args.port and args.port.lower() != "auto":
            device = args.port
            description = "указан вручную"
        else:
            found = detect_serial_port()
            if found is None:
                print(
                    "ESP32-S3 USB-CDC не найден. Подключите плату "
                    "или укажите --port COMx.",
                    file=sys.stderr,
                )
                print_ports()
                return 1
            device, description = found
        print(
            f"USB: {device} ({description}), {args.baud} бод",
            flush=True,
        )
    print(f"TCP: {args.host}:{tcp_port}", flush=True)

    serial_connection: serial.Serial | None = None
    sent = 0
    while True:
        try:
            payload = fetch_snapshot(args.host, tcp_port)
        except (OSError, ValueError) as exc:
            print(f"TCP: ошибка: {exc}", flush=True)
            if args.once:
                return 1
            time.sleep(min(2.0, args.interval))
            continue

        raw = payload.encode("utf-8")
        if len(raw) > MAX_PAYLOAD_BYTES:
            print(
                f"JSON {len(raw)} байт > {MAX_PAYLOAD_BYTES}; пропуск",
                flush=True,
            )
        elif args.dry_run:
            print(payload, flush=True)
        else:
            try:
                if serial_connection is None:
                    serial_connection = open_serial(device, args.baud)
                serial_connection.write(raw + b"\n")
                serial_connection.flush()
                sent += 1
                print(
                    f"USB: отправлено {len(raw)} байт (всего {sent})",
                    flush=True,
                )
                # Всегда вычитываем ответы устройства (heartbeat/ACK),
                # чтобы не переполнялся TX-буфер USB-CDC.
                deadline = time.monotonic() + 0.35
                while time.monotonic() < deadline:
                    pending = serial_connection.in_waiting
                    if pending:
                        answer = serial_connection.read(pending)
                        if args.print_device:
                            for line in answer.decode(
                                "utf-8", errors="replace"
                            ).splitlines():
                                if line.strip():
                                    print(
                                        f"DEVICE: {line.strip()}", flush=True
                                    )
                    time.sleep(0.03)
            except (serial.SerialException, OSError) as exc:
                print(f"USB: ошибка: {exc}", flush=True)
                if serial_connection is not None:
                    try:
                        serial_connection.close()
                    except serial.SerialException:
                        pass
                    serial_connection = None
                if args.once:
                    return 1

        if args.once:
            break
        time.sleep(args.interval)

    if serial_connection is not None:
        serial_connection.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
