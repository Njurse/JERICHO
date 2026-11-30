"""The tkinter setup wizard. A skin over the same functions the CLI calls:
every action logs the equivalent command line.

Look: graphite background, teal for identity/buttons/progress, white for
headings, condensed uppercase headings over a readable UI font, and large
cinematic panels. Pictures are read from JERICHO/CORE/wizard/ (logo.png,
panels/splash_panel.png, panels/side_panel.png, boxart/<game>.png); replacing a
file replaces the picture, and a missing one falls back to plain text.
"""

import base64
import io
import json
import os
import queue
import subprocess
import sys
import threading

import tkinter as tk
from tkinter import filedialog, font as tkfont, messagebox, ttk

from . import __version__
from .errors import SetupError
from .folderimport import import_folder
from .install import add_image
from .profiles import BY_ID
from .store import default_games_dir, find_repo_root, load_game, publish_game, verify_game

SHOW_DRIVER_PC = True        # set False to hide the Driver (PC) card
PROFILES = [BY_ID[i] for i in ("driver2", "driver1", "driver1-euro43") + (("driverpc",) if SHOW_DRIVER_PC else ())]     # display order
BOXART = {"driver2": "driver2", "driver1": "driver1", "driver1-euro43": "euro43", "driverpc": "driverpc"}
IMG_EXT = (".png", ".jpg", ".jpeg", ".jfif", ".webp", ".gif", ".bmp")

BG, CARD, LINE, HDR = "#1b2024", "#252c32", "#3a434b", "#12161a"
TX, MU = "#ffffff", "#a3adb5"
AC, AC_DK = "#00b3a4", "#00877d"
OK, WARN, BAD = "#4cd9a0", "#e8c14a", "#ff7b7b"
BTN2, BTN2_HI = "#2e373e", "#3a454d"
INK = "#04110f"                     # text on teal

BLURB = {
    "driver2": "The base game. It has two discs: add both and they merge into one folder.",
    "driver1": "Needed for the Driver 1 cities and cars.",
    "driver1-euro43": "Optional. Only needed for Beta Miami. A folder with LEVELS and SOUND is fine.",
    "driverpc": "Optional. The 1999 PC release (folder or disc). Stored for later; nothing uses it yet.",
}


class Cancelled(Exception):
    pass


def have_pillow():
    try:
        import PIL  # noqa: F401
        return True
    except ImportError:
        return False


def ensure_pillow(repo):
    """The bake already installs Pillow; use its helper so JPG/WebP pictures show."""
    if have_pillow() or not repo:
        return
    dep = os.path.join(repo, "JERICHO", "MODS", "bake", "tools", "require_deps.py")
    if os.path.isfile(dep):
        try:
            subprocess.run([sys.executable, dep], timeout=240)
        except (OSError, subprocess.SubprocessError):
            pass


def load_image(path, max_w, max_h):
    """A PhotoImage scaled to fit, or None (Pillow: any format; without: PNG/GIF only)."""
    if not path or not os.path.isfile(path):
        return None
    try:
        from PIL import Image
        im = Image.open(path)
        im.thumbnail((max_w, max_h))
        buf = io.BytesIO()
        im.convert("RGBA").save(buf, "PNG")
        return tk.PhotoImage(data=base64.b64encode(buf.getvalue()))
    except ImportError:
        try:
            img = tk.PhotoImage(file=path)
            k = max(1, -(-img.width() // max_w), -(-img.height() // max_h))
            return img.subsample(k) if k > 1 else img
        except tk.TclError:
            return None
    except Exception:
        return None


class App(tk.Tk):
    def __init__(self, repo_root, games_dir):
        super().__init__()
        self.repo, self.games = repo_root, games_dir
        self.title("JERICHO Setup")
        self.geometry("900x800")
        self.minsize(780, 700)
        self.configure(bg=BG)
        fams = set(tkfont.families())
        base = "Segoe UI" if "Segoe UI" in fams else "Helvetica"
        cond = next((f for f in ("Bahnschrift SemiBold Condensed", "Bahnschrift Condensed", "Bahnschrift SemiCondensed", "Arial Narrow") if f in fams), None)
        self.condensed = cond is not None
        head = cond or base                         # technical, condensed; falls back to bold UI font
        self.f_body, self.f_small = (base, 10), (base, 9)
        self.f_head, self.f_big = (head, 14 if cond else 12, "bold"), (head, 26 if cond else 20, "bold")
        st = ttk.Style(self)
        st.theme_use("clam")
        st.configure("T.Horizontal.TProgressbar", troughcolor=HDR, background=AC, bordercolor=LINE, lightcolor=AC, darkcolor=AC)
        self.q, self.cancel_ev, self.busy = queue.Queue(), threading.Event(), False
        self.images = []
        self.prefs_path = os.path.join(repo_root, "JERICHO", "CONFIG", "setup_gui.json") if repo_root else None
        self.after(80, self._poll)
        if self._pref("skip_splash"):
            self.build_main()
        else:
            self.build_splash()

    # ---- preferences / assets ----------------------------------------
    def _pref(self, key):
        try:
            with open(self.prefs_path, "r", encoding="utf-8") as f:
                return json.load(f).get(key)
        except (OSError, ValueError, TypeError):
            return None

    def _set_pref(self, key, val):
        if not self.prefs_path:
            return
        try:
            try:
                with open(self.prefs_path, "r", encoding="utf-8") as f:
                    d = json.load(f)
            except (OSError, ValueError):
                d = {}
            d[key] = val
            os.makedirs(os.path.dirname(self.prefs_path), exist_ok=True)
            with open(self.prefs_path, "w", encoding="utf-8") as f:
                json.dump(d, f)
        except OSError:
            pass

    def find_asset(self, *bases):
        """First existing JERICHO/CORE/wizard/<base>.<ext> (or an absolute-from-repo path)."""
        if not self.repo:
            return None
        for b in bases:
            for e in ([""] if os.path.splitext(b)[1] else IMG_EXT):
                p = os.path.join(self.repo, *("JERICHO/CORE/wizard/" + b + e).split("/"))
                if os.path.isfile(p):
                    return p
        return None

    def btn(self, parent, text, cmd, primary=False, state="normal"):
        return tk.Button(parent, text=text, command=cmd, relief="flat", bd=0, padx=14, pady=5, font=self.f_body, state=state,
                         bg=AC if primary else BTN2, fg=INK if primary else TX,
                         activebackground=AC_DK if primary else BTN2_HI, activeforeground=INK if primary else TX,
                         disabledforeground="#6b767e", highlightthickness=1, highlightbackground=AC if primary else LINE, cursor="hand2")

    def header(self, parent):
        bar = tk.Frame(parent, bg=HDR)
        img = load_image(self.find_asset("logo"), 300, 56)
        if img:
            self.images.append(img)
            tk.Label(bar, image=img, bg=HDR, bd=0).pack(side="left", padx=16, pady=8)
        else:
            tk.Label(bar, text="JERICHO", font=self.f_big, fg=TX, bg=HDR).pack(side="left", padx=18, pady=12)
        tk.Label(bar, text="GAME SETUP", font=self.f_head, fg=AC, bg=HDR).pack(side="right", padx=20)
        bar.pack(fill="x")
        tk.Frame(parent, bg=AC, height=2).pack(fill="x")

    # ---- splash ------------------------------------------------------
    def build_splash(self):
        self.splash = f = tk.Frame(self, bg=BG)
        f.pack(fill="both", expand=True)
        img = load_image(self.find_asset("panels/splash_panel"), 860, 376)
        if img:
            self.images.append(img)
            tk.Label(f, image=img, bg=BG, bd=0).pack(pady=(0, 6))
        else:
            self.header(f)
        tk.Label(f, text="WELCOME TO JERICHO SETUP", font=self.f_big, fg=TX, bg=BG).pack(pady=(14, 4))
        tk.Label(f, text="Point JERICHO at the Driver games you own. Everything stays on this computer.\n"
                         "Each game is optional: set up what you have, and come back for the rest any time.",
                 font=self.f_body, fg=MU, bg=BG, justify="center").pack(pady=8)
        self.skip = tk.BooleanVar(value=False)
        tk.Checkbutton(f, text="Skip this screen next time", variable=self.skip, bg=BG, fg=MU, activebackground=BG, activeforeground=TX,
                       selectcolor=HDR, font=self.f_small, bd=0, highlightthickness=0).pack()
        self.btn(f, "Get started", self.leave_splash, primary=True).pack(pady=14)
        tk.Label(f, text="v%s" % __version__, font=self.f_small, fg="#6b767e", bg=BG).pack(side="bottom", pady=6)

    def leave_splash(self):
        if self.skip.get():
            self._set_pref("skip_splash", True)
        self.splash.destroy()
        self.build_main()

    # ---- main window -------------------------------------------------
    def build_main(self):
        self.header(self)
        bar = tk.Frame(self, bg=HDR, highlightthickness=1, highlightbackground=LINE)
        bar.pack(side="bottom", fill="x")
        self.status = tk.Label(bar, text="Games folder: %s" % self.games, fg=MU, bg=HDR, font=self.f_small, anchor="w")
        self.status.pack(side="left", padx=14, pady=12)
        self.cancel_btn = self.btn(bar, "Cancel", self.cancel, state="disabled")
        self.cancel_btn.pack(side="right", padx=(6, 14), pady=8)
        self.finish_btn = self.btn(bar, "Finish", self.finish, primary=True, state="disabled")
        self.finish_btn.pack(side="right", padx=(6, 14), pady=8)
        self.log_btn = self.btn(bar, "Show details", self.toggle_log)
        self.log_btn.pack(side="right", padx=6, pady=8)
        self.progress = ttk.Progressbar(bar, style="T.Horizontal.TProgressbar", length=200, maximum=100)
        self.progress.pack(side="right", padx=8)
        main = tk.Frame(self, bg=BG)
        main.pack(fill="both", expand=True)
        side = load_image(self.find_asset("panels/side_panel"), 230, 520)
        if side:
            self.images.append(side)
            sf = tk.Frame(main, bg=HDR)
            sf.pack(side="left", fill="y")
            tk.Label(sf, image=side, bg=HDR, bd=0).pack(side="top")
        body = tk.Frame(main, bg=BG)
        body.pack(side="left", fill="both", expand=True)
        tk.Label(body, text="YOUR GAMES", font=self.f_head, fg=TX, bg=BG, anchor="w").pack(fill="x", padx=22, pady=(14, 0))
        tk.Label(body, text="Every game is optional. Add a disc image (.cue or .iso), or a folder you already have, such as your REDRIVER2 DRIVER2 folder.",
                 font=self.f_body, fg=MU, bg=BG, anchor="w", justify="left", wraplength=560).pack(fill="x", padx=22, pady=(0, 6))
        self.cards = {}
        for prof in PROFILES:
            self.build_card(body, prof)
        self.logwrap = tk.Frame(body, bg=BG)
        self.logbox = tk.Text(self.logwrap, height=9, bg=HDR, fg="#cfe9e6", insertbackground=TX, relief="flat", font=("Consolas" if sys.platform == "win32" else "Courier", 9),
                              wrap="word", state="disabled", highlightthickness=1, highlightbackground=LINE)
        self.logbox.pack(fill="both", expand=True, padx=22, pady=(4, 10))
        self.log_shown = False
        self.refresh_games()

    def build_card(self, parent, prof):
        card = tk.Frame(parent, bg=CARD, highlightthickness=1, highlightbackground=LINE)
        card.pack(fill="x", padx=22, pady=5)
        box = tk.Frame(card, bg=HDR, width=108, height=108)
        box.pack(side="left", padx=12, pady=12)
        box.pack_propagate(False)
        img = load_image(self.find_asset("boxart/" + BOXART[prof.id]), 104, 104)
        if img:
            self.images.append(img)
            tk.Label(box, image=img, bg=HDR, bd=0).place(relx=.5, rely=.5, anchor="center")
        else:
            tk.Label(box, text=prof.title, bg=HDR, fg=MU, font=self.f_small, wraplength=96).place(relx=.5, rely=.5, anchor="center")
        mid = tk.Frame(card, bg=CARD)
        mid.pack(side="left", fill="both", expand=True, pady=10)
        tk.Label(mid, text=prof.title.upper(), font=self.f_head, fg=TX, bg=CARD, anchor="w").pack(fill="x")
        stat = tk.Label(mid, text="", font=self.f_body, fg=MU, bg=CARD, anchor="w")
        stat.pack(fill="x")
        tk.Label(mid, text=BLURB[prof.id], font=self.f_small, fg=MU, bg=CARD, anchor="w", justify="left", wraplength=380).pack(fill="x", pady=(0, 6))
        row = tk.Frame(mid, bg=CARD)
        row.pack(fill="x")
        add = self.btn(row, "Add disc image…", lambda g=prof.id: self.pick_disc(g), primary=True)
        fol = self.btn(row, "Use a folder…", lambda g=prof.id: self.pick_folder(g))
        adopt = self.btn(row, "Move my %s folder here" % prof.legacy_dir, lambda g=prof.id: self.adopt(g))
        ver = self.btn(row, "Verify", lambda g=prof.id: self.verify(g))
        add.pack(side="left", padx=(0, 6))
        fol.pack(side="left", padx=(0, 6))
        self.cards[prof.id] = {"stat": stat, "add": add, "adopt": adopt, "verify": ver}

    def legacy_folder(self, prof):
        if not prof.legacy_dir:
            return None
        d = os.path.join(self.repo or "", prof.legacy_dir)
        return d if self.repo and os.path.isdir(d) and not os.path.islink(d) else None

    def refresh_games(self):
        any_ready = any(load_game(self.games, p.id) for p in PROFILES)
        self.finish_btn.configure(state="normal" if any_ready else "disabled")
        for prof in PROFILES:
            c = self.cards[prof.id]
            g = load_game(self.games, prof.id)
            if g:
                if prof.id == "driver2":
                    have = {d.get("disc_no", 0) for d in g["discs"]}
                    detail = " · disc 1 %s · disc 2 %s" % ("✓" if 1 in have else "(not added)", "✓" if 2 in have else "(not added)")
                    if not have & {1, 2}:
                        detail = " · %d disc(s)" % len(g["discs"])
                else:
                    detail = " · %d file(s)" % len(g["files"])
                music = " · %d music track(s)" % len(g["audio"]) if g.get("audio") else ""
                c["stat"].configure(text="Ready%s%s" % (detail, music), fg=OK)
                c["add"].configure(text="Add another disc…" if prof.id == "driver2" else "Add again…", bg=BTN2, fg=TX,
                                   highlightbackground=LINE, activebackground=BTN2_HI, activeforeground=TX)
            else:
                c["stat"].configure(text="Not set up", fg=MU)
            c["adopt"].pack_forget()
            c["verify"].pack_forget()
            if not g and self.legacy_folder(prof):
                c["adopt"].pack(side="left", padx=(0, 6))
            if g:
                c["verify"].pack(side="left", padx=(0, 6))

    def finish(self):
        ready = [p.title for p in PROFILES if load_game(self.games, p.id)]
        todo = [p.title for p in PROFILES if p.id in ("driver2", "driver1") and not load_game(self.games, p.id)]
        msg = "Ready: %s.\n" % ", ".join(ready)
        if todo:
            msg += "Not set up (optional): %s. Run setup again any time to add %s.\n" % (", ".join(todo), "it" if len(todo) == 1 else "them")
        if load_game(self.games, "driver1") and load_game(self.games, "driver2"):
            msg += "\nNext: run BAKE_D1_CARS to build the Driver 1 cars."
        messagebox.showinfo("Setup finished", msg)
        self.destroy()

    def toggle_log(self):
        self.log_shown = not self.log_shown
        if self.log_shown:
            self.logwrap.pack(fill="both", expand=True)
        else:
            self.logwrap.pack_forget()
        self.log_btn.configure(text="Hide details" if self.log_shown else "Show details")

    def log(self, line):
        self.logbox.configure(state="normal")
        self.logbox.insert("end", line + "\n")
        self.logbox.see("end")
        self.logbox.configure(state="disabled")

    # ---- actions -------------------------------------------------------
    def pick_disc(self, game):
        p = filedialog.askopenfilename(title="Choose a disc image", filetypes=[("Disc images", "*.cue *.iso *.bin *.img"), ("All files", "*.*")])
        if p:
            self.run("add --game %s \"%s\"" % (game, p), lambda cb: add_image(p, self.games, force_game=game, progress=cb), game)

    def pick_folder(self, game):
        p = filedialog.askdirectory(title="Choose the folder that contains LEVELS")
        if p:
            self.run("import --game %s \"%s\"" % (game, p), lambda cb: import_folder(p, self.games, force_game=game, progress=cb), game)

    def adopt(self, game):
        prof = BY_ID[game]
        d = self.legacy_folder(prof)
        if not messagebox.askyesno("Move folder", "Move %s into the games folder?\n\nIt is copied and checked first; your original is removed only after that. "
                                   "%s will still work afterwards." % (d, prof.legacy_dir)):
            return
        self.run("import --move --game %s \"%s\"" % (game, d), lambda cb: import_folder(d, self.games, force_game=game, move=True, progress=cb), game)

    def verify(self, game):
        self.run("verify %s" % game, lambda cb: ("verify", verify_game(self.games, game)), game)

    # ---- running work on a thread ---------------------------------------
    def run(self, cli, fn, game=None):
        if self.busy:
            return
        self.busy = True
        self.cancel_ev.clear()
        self.cancel_btn.configure(state="normal")
        self.progress.configure(value=0)
        self.log("> jericho_setup --games-dir \"%s\" %s" % (self.games, cli))
        self.status.configure(text="Working… you can keep this window open.")

        def cb(stage, done, total, label):
            if self.cancel_ev.is_set():
                raise Cancelled()
            self.q.put(("progress", done, total, label))

        def work():
            try:
                self.q.put(("done", fn(cb), game))
            except Cancelled:
                self.q.put(("cancelled", None, game))
            except SetupError as e:
                self.q.put(("error", e, game))
            except Exception as e:                      # never leave the window stuck
                self.q.put(("error", SetupError("something unexpected went wrong (%s)." % e, "this is a bug in the setup tool.",
                                                 "open Show details, copy the text, and report it."), game))
        threading.Thread(target=work, daemon=True).start()

    def cancel(self):
        self.cancel_ev.set()
        self.status.configure(text="Stopping… nothing half-finished is kept.")

    def _poll(self):
        try:
            while True:
                ev = self.q.get_nowait()
                if ev[0] == "progress":
                    if ev[2]:
                        self.progress.configure(value=ev[1] * 100.0 / ev[2])
                else:
                    self._finish(*ev)
        except queue.Empty:
            pass
        self.after(80, self._poll)

    def _finish(self, kind, payload, game):
        self.busy = False
        self.cancel_btn.configure(state="disabled")
        if kind == "done":
            self.progress.configure(value=100)
            if isinstance(payload, tuple) and payload[0] == "verify":
                bad = payload[1]
                self.log("verify %s: %s" % (game, "ok" if not bad else "%d problem(s)" % len(bad)))
                for b in bad[:30]:
                    self.log("    " + b)
                self.status.configure(text="All files verified." if not bad else "%d file(s) need attention. See the details." % len(bad))
                if bad and not self.log_shown:
                    self.toggle_log()
            else:
                self.log("done: %s" % payload["title"])
                self.status.configure(text="%s is ready." % payload["title"])
                if self.repo:
                    try:
                        self.log("publish: %s" % publish_game(self.games, payload, self.repo))
                    except SetupError as e:
                        self.log("note: " + e.what)
        elif kind == "cancelled":
            self.progress.configure(value=0)
            self.log("cancelled")
            self.status.configure(text="Cancelled. Nothing was changed.")
        else:
            self.progress.configure(value=0)
            self.log(payload.render())
            self.status.configure(text="That didn't work.")
            messagebox.showerror("JERICHO setup", "%s\n\nLikely cause: %s\n\nWhat to do: %s" % (payload.what, payload.cause, payload.todo))
        self.refresh_games()


def run(games_dir=None, repo_root=None):
    repo = repo_root or find_repo_root()
    ensure_pillow(repo)
    App(repo, games_dir or default_games_dir(repo)).mainloop()
