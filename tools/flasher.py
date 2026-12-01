"""Flash a kanofw image to the Fosi DAP Neo over USB recovery mode (Rockusb), Windows only.

    python tools\\flasher.py                 window: pick an image, press Flash
    python tools\\flasher.py --cli IMAGE     same without a window

Recovery mode: power off, unplug USB, hold VOL+ VOL- OK, plug in USB, release after 3-5 s.
Needs the Rockchip USB driver (rockusb.sys) that Windows installs for VID 2207 PID 262D.
"""
import argparse
import queue
import struct
import sys
import threading
import time
from pathlib import Path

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
OPCODE_RESET = 0xFF
DIRECTION_IN = 0x80
TIMEOUT_MS = 8000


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
    incoming = opcode == OPCODE_READ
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

    def read(self, lba, sectors):
        tag = self._next_tag()
        length = sectors * SECTOR
        self.transport.send(command_block(tag, OPCODE_READ, length, lba, sectors))
        data = self.transport.receive(length)
        check_status(self.transport.receive(13), tag, f"read at sector {lba}")
        if len(data) != length:
            raise FlashError(f"read at sector {lba}: got {len(data)} of {length} bytes")
        return data

    def write(self, lba, data):
        tag = self._next_tag()
        self.transport.send(command_block(tag, OPCODE_WRITE, len(data), lba, len(data) // SECTOR))
        self.transport.send(data)
        check_status(self.transport.receive(13), tag, f"write at sector {lba}")

    def reset(self):
        tag = self._next_tag()
        try:
            self.transport.send(command_block(tag, OPCODE_RESET, 0))
            self.transport.receive(13)
        except (OSError, FlashError):
            pass


def flash(device, image, progress):
    payload = check_image(image)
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
    import winreg
    base = r"SYSTEM\CurrentControlSet\Control\DeviceClasses\{a5dcbf10-6530-11d2-901f-00c04fb951ed}"
    found = []
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, base) as key:
            for index in range(winreg.QueryInfoKey(key)[0]):
                name = winreg.EnumKey(key, index)
                if DEVICE_ID in name.lower() and _present(name):
                    found.append("\\\\?\\" + name[4:])
    except OSError:
        return None
    return found[0] if len(found) == 1 else None


def _present(name):
    import subprocess
    instance = name[4:].split("#{")[0].replace("#", "\\")
    result = subprocess.run(["powershell", "-NoProfile", "-Command",
                             f"(Get-PnpDevice -PresentOnly -InstanceId '{instance}' "
                             "-ErrorAction SilentlyContinue).Status"],
                            capture_output=True, text=True, creationflags=0x08000000)
    return result.stdout.strip() == "OK"


def wait_and_flash(image, progress, stop):
    progress(0.0, "Waiting for the player in recovery mode")
    path = None
    while path is None:
        if stop.is_set():
            raise FlashError("cancelled")
        path = find_device()
        if path is None:
            time.sleep(1)
    time.sleep(2)
    transport = WindowsTransport(path)
    try:
        flash(Rockusb(transport), image, progress)
    finally:
        transport.close()


def newest_image():
    out = Path(__file__).resolve().parent.parent / "out"
    images = sorted(out.glob("DP3_V*.IMG"), key=lambda path: path.stat().st_mtime)
    return images[-1] if images else None


def run_cli(path):
    image = Path(path).read_bytes()
    check_image(image)
    last = [-1]

    def progress(fraction, text):
        percent = int(fraction * 100)
        if percent // 10 != last[0] // 10 or text == "Done":
            print(f"{percent:3d}%  {text}", flush=True)
            last[0] = percent

    wait_and_flash(image, progress, threading.Event())
    print("Flashed. Unplug USB, press the reset pinhole, then press Power.")


def run_window(close_after_ms=None):
    import tkinter as tk
    from tkinter import filedialog, ttk

    root = tk.Tk()
    root.title("kanofw flasher")
    root.resizable(False, False)
    frame = ttk.Frame(root, padding=16)
    frame.grid()
    chosen = tk.StringVar(value=str(newest_image() or ""))
    status = tk.StringVar(value="Choose an image, then press Flash.")
    events = queue.Queue()
    stop = threading.Event()
    worker = [None]

    ttk.Label(frame, text="Firmware image").grid(row=0, column=0, sticky="w")
    ttk.Entry(frame, textvariable=chosen, width=58).grid(row=1, column=0, sticky="we")

    def browse():
        path = filedialog.askopenfilename(filetypes=[("Firmware image", "*.IMG"), ("All", "*")])
        if path:
            chosen.set(path)

    ttk.Button(frame, text="Browse", command=browse).grid(row=1, column=1, padx=(8, 0))
    steps = ("1. Power the player off and unplug USB.\n"
             "2. Hold VOL+, VOL- and OK, plug in USB, release after 3-5 s.\n"
             "3. The screen stays black; flashing starts by itself.")
    ttk.Label(frame, text=steps, justify="left").grid(row=2, column=0, columnspan=2,
                                                      sticky="w", pady=12)
    bar = ttk.Progressbar(frame, length=440, maximum=1000)
    bar.grid(row=3, column=0, columnspan=2, sticky="we")
    ttk.Label(frame, textvariable=status, wraplength=440).grid(row=4, column=0, columnspan=2,
                                                               sticky="w", pady=(8, 12))
    button = ttk.Button(frame, text="Flash")
    button.grid(row=5, column=1, sticky="e")

    def work(image):
        try:
            wait_and_flash(image, lambda fraction, text: events.put(("progress", fraction, text)),
                           stop)
            events.put(("finished", "Flashed. Unplug USB, press the reset pinhole, then press "
                                    "Power."))
        except (FlashError, OSError) as error:
            events.put(("finished", f"Not flashed: {error}"))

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
    parser.add_argument("--smoke", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if sys.platform != "win32":
        sys.exit("The flasher needs Windows and the Rockchip USB driver.")
    try:
        if args.cli:
            run_cli(args.cli)
        else:
            run_window(1500 if args.smoke else None)
    except (FlashError, OSError) as error:
        sys.exit(f"Not flashed: {error}. Unplug USB, enter recovery mode again and retry.")


if __name__ == "__main__":
    main()
