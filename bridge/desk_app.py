"""Entry point for the portable Agent Desk bridge on Windows."""

import os
import sys
from pathlib import Path

DEFAULT_PORT = 47824
ESPRESSIF_USB_SERIAL_JTAG = (0x303A, 0x1001)


def snapshot_path():
    local_data = Path(os.environ.get("LOCALAPPDATA") or Path.home() / "AppData" / "Local")
    return local_data / "AgentDesk" / "desk-live.json"


def choose_serial_port():
    from serial.tools import list_ports

    while True:
        ports = sorted(list_ports.comports())
        espressif = [port for port in ports if (port.vid, port.pid) == ESPRESSIF_USB_SERIAL_JTAG]
        if len(espressif) == 1:
            return espressif[0].device

        if ports:
            print("Choose the serial port for your Agent Desk:")
            for index, port in enumerate(ports, start=1):
                print(f"  {index}. {port.device} - {port.description}")
        else:
            print("No serial ports found. Connect Agent Desk with a USB data cable.")
        choice = input("Port number, R to rescan, or 0 to start without USB: ").strip().lower()
        if choice == "0":
            return None
        if choice.isdecimal() and len(choice) <= len(str(len(ports))):
            index = int(choice)
            if 1 <= index <= len(ports):
                return ports[index - 1].device
        if choice != "r":
            print("Choose a listed number, R, or 0.")


def offer_hook_setup():
    import desk_bridge

    try:
        if desk_bridge.user_hooks_configured(DEFAULT_PORT):
            return
        answer = input("Set up user hooks for Codex and Claude Code, plus context % if no Claude status line exists? [y/N] ")
        if answer.strip().lower() in {"y", "yes"}:
            for path in desk_bridge.install_user_hooks(DEFAULT_PORT):
                print(f"  {path}")
            print("Restart Claude Code to load the hooks. Review and trust the Codex hooks in /hooks or Settings.")
    except (OSError, ValueError) as error:
        print(f"User hooks could not be set up: {error}", file=sys.stderr)


def run_interactive(args):
    import desk_bridge

    try:
        print("Agent Desk Bridge")
        serial_port = choose_serial_port()
        offer_hook_setup()
        if serial_port:
            args.extend(("--serial-port", serial_port))
            print(f"USB: {serial_port}. Waiting for the Agent Desk firmware.")
        print("Keep this window open while using Agent Desk. Press Ctrl+C to stop.")
        result = desk_bridge.main(args)
        if result:
            input("Press Enter to close. ")
        return result
    except (EOFError, KeyboardInterrupt):
        return 0
    except OSError as error:
        print(f"Agent Desk could not start: {error}", file=sys.stderr)
        try:
            input("Press Enter to close. ")
        except (EOFError, KeyboardInterrupt):
            pass
        return 1


def main(argv=None):
    argv = list(sys.argv[1:] if argv is None else argv)
    if argv[:1] == ["hook"]:
        # A tool can start several short-lived hooks. Do not load serial
        # discovery, the HTTP server or session-log watchers in those processes.
        import desk_hook
        return desk_hook.main(argv[1:])

    import desk_bridge
    args = ["--snapshot", str(snapshot_path()), "--codex-auto"]
    return desk_bridge.main([*args, *argv]) if argv else run_interactive(args)


if __name__ == "__main__":
    sys.exit(main())
