"""Windowed release installer. Conversion runs in a separate windowless process."""
import multiprocessing
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

APP = Path(__file__).resolve().parent
NAME = "TimeSplitters-X"


def prepare(image, parent, work):
    # The parent creates a private staging directory on the destination volume.
    with (work / "progress.txt").open("x", encoding="utf8") as log:
        def report(percent, message):
            print(percent, message, file=log, flush=True)

        try:
            for k in ("TEMP", "TMP", "TMPDIR", "HOME", "USERPROFILE", "LOCALAPPDATA", "APPDATA"):
                os.environ[k] = str(work)
            tempfile.tempdir = str(work)
            dest = parent / NAME
            if os.path.lexists(dest):
                raise ValueError("This folder already contains TimeSplitters-X. Choose a different location.")
            xbe = APP / "default.xbe"
            if not xbe.is_file():
                raise ValueError("Setup is missing its built-in Xbox executable. Download a fresh copy.")
            if not image.is_file():
                raise ValueError("Choose your USA v2.00 disc image (.iso or .bin).")
            if shutil.disk_usage(parent).free < 3 * 1024**3:
                raise ValueError("Choose a drive with at least 3 GB free.")
            report(2, "Checking the disc image…")
            import install_xbox as disc
            disc.check_player(xbe)
            iso = work / "disc.iso"
            disc.image_to_iso(image, iso)
            report(9, "Reading game files…")
            source = work / "game"
            disc.extract(iso, source)
            stage = work / NAME
            stage.mkdir()
            pak = source / "PAK"
            misc = pak / "MISC.PAK"
            report(16, "Preparing Xbox controls and textures…")
            import xboxglyphs
            import xtpbuild
            xboxglyphs.QPM_DIR = str(disc.ROOT / "src/xbox/assets/buttons/qpm")
            xboxglyphs.patch_file(str(misc))
            sys.argv = ["xtpbuild", str(misc), str(stage / "textures.xtn"), "--native"]
            xtpbuild.main()
            report(35, "Preparing models…")
            import xmesh
            xmesh.build(pak, stage / "geometry.xms")
            report(46, "Converting audio. This may take a few minutes…")
            import xaudio
            xaudio.build(source, stage)
            report(82, "Preparing animations…")
            import xanim
            xanim.build(source, stage / "motion.xan")
            report(90, "Preparing levels…")
            import xlevel
            xlevel.build(source, stage / "levels")
            report(96, "Verifying the Xbox folder…")
            disc.check_install(stage)
            for src in [xbe, *(disc.ROOT / "src/xbox/assets" / n for n in
                               ("TitleMeta.xbx", "TitleImage.xbx", "SaveImage.xbx"))]:
                dst = stage / src.name
                shutil.copyfile(src, dst)
                if disc.sha(dst) != disc.sha(src):
                    raise ValueError("Copy failed for " + src.name)
            stage.rename(dest)
            report(100, "Ready to transfer")
        except (Exception, SystemExit) as exc:
            report(-1, " ".join(str(exc).splitlines()) or "Installation failed.")
            return 1
    return 0


def window(check=None):
    import tkinter as tk
    from tkinter import filedialog, messagebox, ttk
    import ctypes
    ctypes.windll.user32.SetProcessDPIAware()
    ui = tk.Tk()
    if check:
        ui.withdraw()
    ui.title("TimeSplitters-X  •  Xbox installer")
    ui.configure(bg="#f5f7fa")
    ui.resizable(False, False)
    style = ttk.Style(ui)
    style.theme_use("clam")
    style.configure("TButton", font=("Segoe UI", 10), padding=(14, 7))
    style.configure("Go.TButton", foreground="white", background="#006b55", borderwidth=0)
    style.map("Go.TButton", background=[("disabled", "#667581"), ("active", "#005541")])
    style.configure("TProgressbar", background="#008766", troughcolor="#dde4ed", thickness=7)
    banner = tk.Frame(ui, bg="#102237", padx=26, pady=18)
    banner.pack(fill="x")
    tk.Label(banner, text=NAME, fg="white", bg="#102237", font=("Segoe UI", 21, "bold")).pack(side="left")
    tk.Label(banner, text="ORIGINAL XBOX   /   v1.1", bg="#102237", fg="#8de7d1",
             font=("Segoe UI", 10, "bold")).pack(side="right")
    body = tk.Frame(ui, bg="#f5f7fa", padx=26, pady=22)
    body.pack(fill="both")
    body.columnconfigure(0, weight=1)

    def label(row, text, bold=False):
        w = tk.Label(body, text=text, anchor="w", justify="left", bg="#f5f7fa",
                     fg="#122a40", font=("Segoe UI", 11, "bold" if bold else "normal"))
        w.grid(row=row, column=0, columnspan=2, sticky="ew", pady=(0, 5))
        return w

    image = tk.StringVar()
    parent = tk.StringVar()
    widgets = []

    def browse(var):
        if var is image:
            path = filedialog.askopenfilename(parent=ui, title="Choose your USA v2.00 disc image",
                                              filetypes=[("Disc images", "*.iso *.bin")])
        else:
            path = filedialog.askdirectory(parent=ui, title="Choose where to create TimeSplitters-X")
        if path:
            var.set(path)

    for row, var, caption in [(0, image, "1    Choose your USA v2.00 disc image (.iso or .bin)"),
                              (2, parent, "2    Choose where to create the TimeSplitters-X folder")]:
        label(row, caption, True)
        field = ttk.Entry(body, width=56, textvariable=var, font=("Segoe UI", 10), state="readonly")
        field.grid(row=row+1, column=0, sticky="nsew", pady=(0, 18))
        button = ttk.Button(body, text="Browse…", command=lambda v=var: browse(v))
        button.grid(row=row+1, column=1, padx=(10, 0), pady=(0, 18))
        widgets.append(button)
    bar = ttk.Progressbar(body, maximum=100)
    bar.grid(row=4, column=0, columnspan=2, sticky="ew", pady=(0, 10))
    status = label(5, "Allow 3 GB of free space. Your original disc image stays unchanged.")
    status.configure(wraplength=ui.winfo_fpixels("4.8i"))
    job = None
    completed = False

    def poll():
        nonlocal job, completed
        proc, work, dest = job
        done = proc.poll()
        path = Path(work.name) / "progress.txt"
        if path.exists():
            lines = path.read_text(encoding="utf8", errors="replace").splitlines()
            if lines and " " in lines[-1]:
                value, text = lines[-1].split(" ", 1)
                if value.lstrip("-").isdigit():
                    bar["value"] = max(0, int(value))
                    status.configure(text=text)
        if done is None:
            ui.after(350, poll)
            return
        job = None
        work.cleanup()
        if done or not (dest / "default.xbe").is_file():
            if bar["value"] != 0:
                status.configure(text="Conversion stopped. Check free space and extract the entire ZIP again.")
            if check:
                ui.destroy()
                return
            messagebox.showerror("Could not create the Xbox folder", status.cget("text"), parent=ui)
            for w in widgets:
                w.configure(state="normal")
            return
        status.configure(text="Ready! Copy the entire TimeSplitters-X folder to your Xbox games folder, then launch default.xbe.")
        go.configure(text="Show Xbox folder", command=lambda: os.startfile(dest.parent), state="normal")
        completed = True
        if check:
            ui.destroy()

    def start():
        nonlocal job
        if not image.get() or not parent.get():
            messagebox.showinfo(NAME, "Choose both a disc image and an output location.", parent=ui)
            return
        dest = Path(parent.get()) / NAME
        try:
            work = tempfile.TemporaryDirectory(dir=parent.get(), prefix="TSX-", ignore_cleanup_errors=True)
            proc = subprocess.Popen([sys.executable, "--prepare", image.get(), parent.get(), work.name],
                                    creationflags=subprocess.CREATE_NO_WINDOW)
        except OSError as exc:
            if check:
                raise
            messagebox.showerror(NAME, str(exc), parent=ui)
            return
        job = (proc, work, dest)
        for w in widgets:
            w.configure(state="disabled")
        status.configure(text="Starting…")
        bar["value"] = 0
        ui.after(350, poll)

    def close():
        if job:
            messagebox.showinfo(NAME, "Please wait for conversion to finish.", parent=ui)
        else:
            ui.destroy()

    go = ttk.Button(body, text="Create Xbox folder", style="Go.TButton", command=start)
    go.grid(row=6, column=0, columnspan=2, sticky="e", pady=(12, 0))
    widgets.append(go)
    ui.protocol("WM_DELETE_WINDOW", close)
    if check:
        # Exercise the shipped Tk layout, worker startup and progress loop
        # without activating a desktop window or injecting user input.
        ui.update_idletasks()
        if ui.winfo_reqwidth() < 300 or ui.winfo_reqheight() < 150:
            raise RuntimeError("Setup window did not initialize")
        image.set(check[0])
        parent.set(check[1])
        start()
    ui.mainloop()
    if check:
        return 0 if completed else 1


if __name__ == "__main__":
    multiprocessing.freeze_support()
    if len(sys.argv) == 5 and sys.argv[1] == "--prepare":
        sys.exit(prepare(*map(Path, sys.argv[2:])))
    if len(sys.argv) == 4 and sys.argv[1] == "--check-setup":
        sys.exit(window(sys.argv[2:]))
    window()
