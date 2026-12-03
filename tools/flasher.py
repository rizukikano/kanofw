"""Install kanofw on the Fosi DAP Neo: copy the SD card files, then flash the image over USB
recovery mode (Rockusb). Windows only.

    python flasher.py                             window: copy the card files, then flash
    python flasher.py --card E:\\                  copy the card files to drive E: only
    python flasher.py --cli IMAGE [--card E:\\]    the same without a window

The image and the card files are found next to this file (release zip: the .IMG and sdcard\\)
or in out\\ of a checkout.
Recovery mode: power off, unplug USB, hold VOL+ VOL- OK, plug in USB, release after 3-5 s.
Needs the Rockchip USB driver (rockusb.sys) that Windows installs for VID 2207 PID 262D.
"""
import argparse
import filecmp
import queue
import shutil
import struct
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent

SECTOR = 512
SLOTS = (0, 30720)
CHUNK_SECTORS = 16
IMAGE_BYTES = 1048580
MAGIC_OFFSET = 0x1F8
MAGIC = b"RKnanoFW"
BRAND_OFFSET = 0x10
BRAND = b"Rockchip"
DEVICE_ID = "#vid_2207&pid_262d#"
CBW_SIGNATURE = 0x43425355
CSW_SIGNATURE = 0x53425355
OPCODE_READ = 0x14
OPCODE_WRITE = 0x15
OPCODE_FLASH_INFO = 0x1A
OPCODE_CHIP_INFO = 0x1B
OPCODE_RESET = 0xFF
DIRECTION_IN = 0x80
TIMEOUT_MS = 8000
CARD_FILES = ("kanofw.sav", "kanofw.lib", "kanofw.c1", "extra.fnt")
KEPT_FILES = {"kanofw.sav", "kanofw.lib"}
DRIVER_URL = "https://github.com/danielNZ27/Fosi-Dap-Neo-firmware-restore-tool/tree/main/drivers"
WAITING = "Waiting for the player in recovery mode"
NO_DRIVER = ("The player is plugged in, but Windows has no driver for it. Install Rockchip "
             "DriverAssistant (Install Driver); flashing starts once the driver is in. If it "
             "doesn't, unplug and enter recovery mode again.")
FLASHED = ("Flashed. Unplug USB, put the SD card back in, press the reset pinhole, "
           "then press Power.")


class FlashError(Exception):
    pass


def check_image(data):
    if len(data) != IMAGE_BYTES:
        raise FlashError(f"image is {len(data)} bytes, expected {IMAGE_BYTES}")
    if data[MAGIC_OFFSET:MAGIC_OFFSET + len(MAGIC)] != MAGIC or \
            data[BRAND_OFFSET:BRAND_OFFSET + len(BRAND)] != BRAND:
        raise FlashError("not a DAP Neo firmware image (header magic missing)")
    return data[:len(data) // SECTOR * SECTOR]


def command_block(tag, opcode, length, lba=0, sectors=0):
    block = bytes([opcode, 0]) + struct.pack(">I", lba) + b"\0" + struct.pack(">H", sectors)
    block += bytes(16 - len(block))
    incoming = opcode in (OPCODE_READ, OPCODE_FLASH_INFO, OPCODE_CHIP_INFO)
    size = 10 if opcode in (OPCODE_READ, OPCODE_WRITE) else 6
    return struct.pack("<IIIBBB", CBW_SIGNATURE, tag, length,
                       DIRECTION_IN if incoming else 0, 0, size) + block


def check_status(raw, tag, what):
    if len(raw) != 13:
        raise FlashError(f"{what}: short status ({len(raw)} bytes)")
    signature, got_tag, _, result = struct.unpack("<IIIB", raw)
    if signature != CSW_SIGNATURE or got_tag != tag or result != 0:
        raise FlashError(f"{what}: player reported failure (status {result})")


class Rockusb:
    def __init__(self, transport):
        self.transport = transport
        self.tag = 0x4B414E00

    def _next_tag(self):
        self.tag = (self.tag + 1) & 0xFFFFFFFF
        return self.tag

    def _run(self, what, packet, data=None, reply=0):
        tag = struct.unpack_from("<I", packet, 4)[0]
        try:
            self.transport.send(packet)
            if data is not None:
                self.transport.send(data)
            payload = self.transport.receive(reply) if reply else b""
            status = self.transport.receive(13)
        except OSError as error:
            raise FlashError(f"{what}: {error}") from error
        check_status(status, tag, what)
        return payload

    def identify(self):
        """Ask chip and flash info before any read or write, as the stock restore tool and NeoPod
        do. Flash info answers with a full 512-byte packet, so that is what is read."""
        self._run("chip info", command_block(self._next_tag(), OPCODE_CHIP_INFO, 16), reply=16)
        self._run("flash info", command_block(self._next_tag(), OPCODE_FLASH_INFO, 11),
                  reply=SECTOR)

    def read(self, lba, sectors):
        length = sectors * SECTOR
        data = self._run(f"read at sector {lba}",
                         command_block(self._next_tag(), OPCODE_READ, length, lba, sectors),
                         reply=length)
        if len(data) != length:
            raise FlashError(f"read at sector {lba}: got {len(data)} of {length} bytes")
        return data

    def write(self, lba, data):
        self._run(f"write at sector {lba}",
                  command_block(self._next_tag(), OPCODE_WRITE, len(data), lba,
                                len(data) // SECTOR), data=data)

    def reset(self):
        tag = self._next_tag()
        try:
            self.transport.send(command_block(tag, OPCODE_RESET, 0))
            self.transport.receive(13)
        except (OSError, FlashError):
            pass


def flash(device, image, progress):
    payload = check_image(image)
    device.identify()
    sectors = len(payload) // SECTOR
    steps = len(SLOTS) * 2 * sectors
    done = 0
    for slot, base in enumerate(SLOTS, 1):
        for start in range(0, sectors, CHUNK_SECTORS):
            count = min(CHUNK_SECTORS, sectors - start)
            device.write(base + start, payload[start * SECTOR:(start + count) * SECTOR])
            done += count
            progress(done / steps, f"Writing slot {slot} of {len(SLOTS)}")
    for slot, base in enumerate(SLOTS, 1):
        for start in range(0, sectors, CHUNK_SECTORS):
            count = min(CHUNK_SECTORS, sectors - start)
            if device.read(base + start, count) != payload[start * SECTOR:(start + count) * SECTOR]:
                raise FlashError(f"slot {slot} differs from the image at sector {start}; "
                                 "flash again before restarting the player")
            done += count
            progress(done / steps, f"Checking slot {slot} of {len(SLOTS)}")
    device.reset()
    progress(1.0, "Done")


class WindowsTransport:
    def __init__(self, path):
        import ctypes
        from ctypes import wintypes
        self.ctypes = ctypes
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)

        class Overlapped(ctypes.Structure):
            _fields_ = [("Internal", ctypes.c_size_t), ("InternalHigh", ctypes.c_size_t),
                        ("Offset", wintypes.DWORD), ("OffsetHigh", wintypes.DWORD),
                        ("hEvent", wintypes.HANDLE)]

        kernel.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
                                       ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD,
                                       wintypes.HANDLE]
        kernel.CreateFileW.restype = wintypes.HANDLE
        kernel.CreateEventW.argtypes = [ctypes.c_void_p, wintypes.BOOL, wintypes.BOOL,
                                        wintypes.LPCWSTR]
        kernel.CreateEventW.restype = wintypes.HANDLE
        for name in ("ReadFile", "WriteFile"):
            getattr(kernel, name).argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD,
                                              ctypes.POINTER(wintypes.DWORD),
                                              ctypes.POINTER(Overlapped)]
            getattr(kernel, name).restype = wintypes.BOOL
        kernel.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
        kernel.WaitForSingleObject.restype = wintypes.DWORD
        kernel.GetOverlappedResult.argtypes = [wintypes.HANDLE, ctypes.POINTER(Overlapped),
                                               ctypes.POINTER(wintypes.DWORD), wintypes.BOOL]
        kernel.CancelIoEx.argtypes = [wintypes.HANDLE, ctypes.POINTER(Overlapped)]
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        self.kernel = kernel
        self.Overlapped = Overlapped
        self.wintypes = wintypes
        invalid = ctypes.c_void_p(-1).value
        access, share, existing, overlapped_flag = 0xC0000000, 3, 3, 0x40000000
        self.inbound = kernel.CreateFileW(path + "\\0", access, share, None, existing,
                                          overlapped_flag, None)
        if self.inbound == invalid:
            raise ctypes.WinError(ctypes.get_last_error())
        self.outbound = kernel.CreateFileW(path + "\\1", access, share, None, existing,
                                           overlapped_flag, None)
        if self.outbound == invalid:
            kernel.CloseHandle(self.inbound)
            raise ctypes.WinError(ctypes.get_last_error())

    def _transfer(self, handle, data, length, writing):
        ctypes, kernel = self.ctypes, self.kernel
        buffer = ctypes.create_string_buffer(data if writing else length)
        overlapped = self.Overlapped()
        overlapped.hEvent = kernel.CreateEventW(None, True, False, None)
        if not overlapped.hEvent:
            raise ctypes.WinError(ctypes.get_last_error())
        count = self.wintypes.DWORD()
        try:
            call = kernel.WriteFile if writing else kernel.ReadFile
            if not call(handle, buffer, length, ctypes.byref(count), ctypes.byref(overlapped)):
                error = ctypes.get_last_error()
                if error != 997:
                    raise ctypes.WinError(error)
                if kernel.WaitForSingleObject(overlapped.hEvent, TIMEOUT_MS) != 0:
                    kernel.CancelIoEx(handle, ctypes.byref(overlapped))
                    kernel.GetOverlappedResult(handle, ctypes.byref(overlapped),
                                               ctypes.byref(count), True)
                    raise FlashError("the player stopped answering (USB timeout)")
                if not kernel.GetOverlappedResult(handle, ctypes.byref(overlapped),
                                                  ctypes.byref(count), False):
                    raise ctypes.WinError(ctypes.get_last_error())
            if writing and count.value != length:
                raise FlashError(f"short USB write: {count.value} of {length} bytes")
            return buffer.raw[:count.value]
        finally:
            kernel.CloseHandle(overlapped.hEvent)

    def send(self, data):
        self._transfer(self.outbound, data, len(data), True)

    def receive(self, length):
        return self._transfer(self.inbound, None, length, False)

    def close(self):
        self.kernel.CloseHandle(self.inbound)
        self.kernel.CloseHandle(self.outbound)


def find_device():
    """Return (path, unready): the Rockusb path of the one player in recovery mode, or None, and
    whether a player is plugged in that Windows has no working driver for."""
    import winreg
    base = r"SYSTEM\CurrentControlSet\Control\DeviceClasses\{a5dcbf10-6530-11d2-901f-00c04fb951ed}"
    paths, unready = [], False
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, base) as key:
            for index in range(winreg.QueryInfoKey(key)[0]):
                name = winreg.EnumKey(key, index)
                if DEVICE_ID not in name.lower():
                    continue
                state = _status(name)
                if state == "OK":
                    paths.append("\\\\?\\" + name[4:])
                elif state == "Error":
                    unready = True
    except OSError:
        return None, False
    return (paths[0] if len(paths) == 1 else None), unready


def _status(name):
    import subprocess
    instance = name[4:].split("#{")[0].replace("#", "\\")
    result = subprocess.run(["powershell", "-NoProfile", "-Command",
                             f"(Get-PnpDevice -PresentOnly -InstanceId '{instance}' "
                             "-ErrorAction SilentlyContinue).Status"],
                            capture_output=True, text=True, creationflags=0x08000000)
    return result.stdout.strip()


def wait_and_flash(image, progress, stop):
    progress(0.0, WAITING)
    path = None
    while path is None:
        if stop.is_set():
            raise FlashError("cancelled")
        path, unready = find_device()
        if path is None:
            progress(0.0, NO_DRIVER if unready else WAITING)
            time.sleep(1)
    time.sleep(2)
    try:
        transport = WindowsTransport(path)
    except OSError as error:
        raise FlashError(f"opening the player: {error}") from error
    try:
        flash(Rockusb(transport), image, progress)
    finally:
        transport.close()


def newest_image():
    for folder, pattern in ((HERE, "*.IMG"), (HERE.parent / "out", "DP3_V*.IMG")):
        images = sorted(folder.glob(pattern), key=lambda path: path.stat().st_mtime)
        if images:
            return images[-1]
    return None


def card_files_folder():
    for folder in (HERE / "sdcard", HERE.parent / "out" / "sdcard"):
        if folder.is_dir():
            return folder
    return None


def copy_card_files(source, card):
    """Copy the card files from source to the card. kanofw.sav and kanofw.lib are copied only when
    missing: they hold the settings and the saved library. kanofw.c1 and extra.fnt are replaced
    when they differ, inside the card's kanofw folder if that is where it keeps them.
    Returns (path on the card, copied) per file."""
    source, card = Path(source), Path(card)
    if not card.is_dir():
        raise FlashError(f"{card} is not a drive or folder")
    missing = [name for name in CARD_FILES if not (source / name).is_file()]
    if missing:
        raise FlashError(f"{', '.join(missing)} missing from {source}")
    actions = []
    for name in CARD_FILES:
        target = card / name
        if name not in KEPT_FILES and not target.exists() and (card / "kanofw" / name).is_file():
            target = card / "kanofw" / name
        copied = not target.exists() or (name not in KEPT_FILES and
                                         not filecmp.cmp(source / name, target, shallow=False))
        if copied:
            shutil.copyfile(source / name, target)
        actions.append((str(target.relative_to(card)), copied))
    return actions


def install_card_files(card):
    source = card_files_folder()
    if source is None:
        raise FlashError(f"no sdcard folder next to {Path(__file__).name}")
    actions = copy_card_files(source, card)
    copied = [name for name, done in actions if done]
    kept = [name for name, done in actions if not done]
    text = "Card ready."
    if copied:
        text += f" Copied {', '.join(copied)}."
    if kept:
        text += f" Kept {', '.join(kept)} already on the card."
    return text + " Eject the card before taking it out."


def removable_drives():
    """Removable drives with media in them, as {"E:\\ (SDCARD)": "E:\\"}."""
    import ctypes
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.SetThreadErrorMode(1, None)
    mask = kernel.GetLogicalDrives()
    found = {}
    for index in range(26):
        root = f"{chr(ord('A') + index)}:\\"
        if not mask >> index & 1 or kernel.GetDriveTypeW(root) != 2:
            continue
        label = ctypes.create_unicode_buffer(261)
        if kernel.GetVolumeInformationW(root, label, len(label), None, None, None, None, 0):
            found[f"{root} ({label.value})" if label.value else root] = root
    return found


def run_cli(path):
    image = Path(path).read_bytes()
    check_image(image)
    last = [None, -1]

    def progress(fraction, text):
        decade = int(fraction * 10)
        if text != last[0] or decade != last[1]:
            print(f"{int(fraction * 100):3d}%  {text}", flush=True)
            last[:] = [text, decade]

    wait_and_flash(image, progress, threading.Event())
    print(FLASHED)


def run_window(close_after_ms=None):
    import tkinter as tk
    import webbrowser
    from tkinter import filedialog, font, ttk

    root = tk.Tk()
    root.title("kanofw installer")
    root.resizable(False, False)
    frame = ttk.Frame(root, padding=16)
    frame.grid()
    chosen = tk.StringVar(value=str(newest_image() or ""))
    drive = tk.StringVar()
    card_status = tk.StringVar()
    status = tk.StringVar()
    events = queue.Queue()
    stop = threading.Event()
    worker = [None]
    drives = {}
    bold = font.nametofont("TkDefaultFont").copy()
    bold.configure(weight="bold")

    def heading(row, text):
        ttk.Label(frame, text=text, font=bold).grid(row=row, column=0, columnspan=2, sticky="w")

    def note(row, text, **options):
        label = ttk.Label(frame, text=text, wraplength=440, justify="left", **options)
        label.grid(row=row, column=0, columnspan=2, sticky="w", pady=(4, 8))
        return label

    heading(0, "1. Copy the card files")
    note(1, "Put the player's SD card in this PC and pick its drive. Settings and the saved "
            "library already on the card are kept, so this also updates a card.")
    picker = ttk.Combobox(frame, textvariable=drive, width=55)
    picker.grid(row=2, column=0, sticky="we")
    copy_button = ttk.Button(frame, text="Copy")
    copy_button.grid(row=2, column=1, padx=(8, 0))
    note(3, "", textvariable=card_status)

    def list_drives():
        drives.clear()
        drives.update(removable_drives())
        picker.configure(values=list(drives))

    def copy():
        target = drives.get(drive.get(), drive.get()).strip()
        if not target:
            card_status.set("Pick the SD card's drive first.")
            return
        copy_button.configure(state="disabled")
        card_status.set("Copying...")

        def work():
            try:
                events.put(("card", install_card_files(target)))
            except (FlashError, OSError) as error:
                events.put(("card", f"Not copied: {error}"))

        threading.Thread(target=work, daemon=True).start()

    picker.configure(postcommand=list_drives)
    copy_button.configure(command=copy)
    list_drives()
    if len(drives) == 1:
        drive.set(next(iter(drives)))

    ttk.Separator(frame).grid(row=4, column=0, columnspan=2, sticky="we", pady=8)
    heading(5, "2. Flash the player")
    ttk.Entry(frame, textvariable=chosen, width=58).grid(row=6, column=0, sticky="we", pady=(4, 0))

    def browse():
        path = filedialog.askopenfilename(filetypes=[("Firmware image", "*.IMG"), ("All", "*")])
        if path:
            chosen.set(path)

    ttk.Button(frame, text="Browse", command=browse).grid(row=6, column=1, padx=(8, 0),
                                                          pady=(4, 0))
    note(7, "Press Flash, then put the player in recovery mode:\n"
            "1. Power it off and unplug USB.\n"
            "2. Hold VOL+, VOL- and OK, plug in USB, release after 3-5 s.\n"
            "3. The screen stays black; flashing starts by itself.")
    link = note(8, "First time on this PC? Install the Rockchip USB driver (DriverAssistant).",
                foreground="blue", cursor="hand2")
    link.bind("<Button-1>", lambda _: webbrowser.open(DRIVER_URL))
    bar = ttk.Progressbar(frame, length=440, maximum=1000)
    bar.grid(row=9, column=0, columnspan=2, sticky="we")
    note(10, "", textvariable=status)
    button = ttk.Button(frame, text="Flash")
    button.grid(row=11, column=1, sticky="e")

    def work(image):
        try:
            wait_and_flash(image, lambda fraction, text: events.put(("progress", fraction, text)),
                           stop)
            events.put(("finished", FLASHED))
        except (FlashError, OSError) as error:
            events.put(("finished", f"Not flashed: {error}. Unplug USB, enter recovery mode "
                                    "again and press Flash."))

    def start():
        if worker[0] is not None:
            stop.set()
            return
        try:
            image = Path(chosen.get()).read_bytes()
            check_image(image)
        except (OSError, FlashError) as error:
            status.set(f"Can't use that file: {error}")
            return
        stop.clear()
        button.configure(text="Cancel")
        worker[0] = threading.Thread(target=work, args=(image,), daemon=True)
        worker[0].start()

    def poll():
        while not events.empty():
            event = events.get()
            if event[0] == "progress":
                bar["value"] = event[1] * 1000
                status.set(event[2])
            elif event[0] == "card":
                card_status.set(event[1])
                copy_button.configure(state="normal")
            else:
                status.set(event[1])
                button.configure(text="Flash")
                worker[0] = None
        root.after(100, poll)

    button.configure(command=start)
    poll()
    if close_after_ms is not None:
        root.after(close_after_ms, root.destroy)
    root.mainloop()


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--cli", metavar="IMAGE")
    parser.add_argument("--card", metavar="DRIVE")
    parser.add_argument("--smoke", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if sys.platform != "win32":
        sys.exit("The flasher needs Windows and the Rockchip USB driver.")
    if args.card:
        try:
            print(install_card_files(args.card))
        except (FlashError, OSError) as error:
            sys.exit(f"Not copied: {error}")
    try:
        if args.cli:
            run_cli(args.cli)
        elif not args.card:
            run_window(1500 if args.smoke else None)
    except (FlashError, OSError) as error:
        sys.exit(f"Not flashed: {error}. Unplug USB, enter recovery mode again and retry.")


if __name__ == "__main__":
    main()
