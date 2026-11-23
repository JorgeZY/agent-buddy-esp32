"""Export the fitted assembly and the Z-up parts with text-to-cad."""

from pathlib import Path

from model import desk_assembly, front_frame, main_shell, pcb_pin_gauge, rear_cover, usb_fit_gauge, wedge_base


ROOT = Path(__file__).resolve().parent


def export():
    assembly = desk_assembly()
    jobs = (
        (front_frame, 'stl/01-front-frame.stl'),
        (main_shell, 'stl/02-main-shell.stl'),
        (rear_cover, 'stl/03-rear-cover.stl'),
        (wedge_base, 'stl/04-wedge-base.stl'),
        (usb_fit_gauge, 'fit-check/usb-portal-gauge.stl'),
        (pcb_pin_gauge, 'fit-check/pcb-four-pin-gauge.stl'),
    )
    for part, filename in jobs:
        path = ROOT / filename
        path.parent.mkdir(exist_ok=True)
        part().export(path, tolerance=0.02)
    assembly.export(ROOT / 'Quiet-Desk-V3.1.step')


if __name__ == '__main__':
    export()
