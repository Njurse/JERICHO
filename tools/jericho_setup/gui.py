"""The setup window, built with CustomTkinter (tkinter underneath, modern widgets).

A skin over the same functions the CLI calls: every action logs the equivalent
command line. Graphite background, teal for identity, buttons and progress,
white headings in a condensed uppercase face, cinematic panels.

Pictures come from JERICHO/CORE/wizard/ (logo.png, panels/splash_panel.png,
panels/side_panel.png, boxart/<game>.png); overwrite a file to replace it, and a
missing one falls back to plain text. requirements.txt (customtkinter, Pillow, numpy) is installed on first run;
if customtkinter cannot be imported the text prompt takes over.
"""

import glob
import json
import os
import queue
import subprocess
import sys
import threading
from tkinter import filedialog, messagebox

from . import __version__
from .errors import SetupError
from .folderimport import import_folder
from .iniedit import get_value, set_value
from .install import add_image
from .profiles import BY_ID, describe_release, release_of
from .paths import register_existing
from .store import (_is_link, default_games_dir, find_repo_root, heal_published, list_games, load_game, published_ok,
                    publish_game, script_cmd, verify_game)

SHOW_DRIVER_PC = True        # set False to hide the Driver (PC) card
ORDER = ("driver2", "driver1", "driver1-euro43") + (("driverpc",) if SHOW_DRIVER_PC else ())
PROFILES = [BY_ID[i] for i in ORDER]
BOXART = {"driver2": "driver2", "driver1": "driver1", "driver1-euro43": "euro43", "driverpc": "driverpc"}
IMG_EXT = (".png", ".jpg", ".jpeg", ".jfif", ".webp", ".gif", ".bmp")

BG, CARD, LINE, HDR = "#20272b", "#2a3237", "#3c474e", "#181e22"
TX, MU, INK = "#ffffff", "#a3adb5", "#04110f"
AC, AC_DK = "#00b3a4", "#00877d"
OK, BTN2, BTN2_HI = "#4cd9a0", "#2e373e", "#3a454d"

BLURB = {
    "driver2": "Base game, 2 discs: add both.",
    "driver1": "Needed for the Driver 1 cities and cars.",
    "driver1-euro43": "For Beta Miami. A LEVELS + SOUND folder works.",
    "driverpc": "1999 PC release. Stored for later.",
}


class Cancelled(Exception):
    pass


def ensure_customtkinter():
    """Import customtkinter, installing it for the player the first time."""
    try:
        import customtkinter  # noqa: F401
        return True
    except ImportError:
        pass
    print("[setup] installing the window toolkit (customtkinter) ...")
    for extra in (["--user"], []):
        try:
            subprocess.run([sys.executable, "-m", "pip", "install", "--disable-pip-version-check", "-q"] + extra + ["customtkinter"],
                           timeout=240, check=True)
            break
        except (OSError, subprocess.SubprocessError):
            continue
    try:
        import customtkinter  # noqa: F401
        return True
    except ImportError:
        return False


def bake_script(repo):
    name = "BAKE_D1_CARS.bat" if sys.platform == "win32" else "BAKE_D1_CARS.sh"
    p = os.path.join(repo or "", name)
    return p if repo and os.path.isfile(p) else None


def bake_result(repo):
    """'ok' / 'failed' / 'skipped-no-driver1' as the bake wrote it, or ''."""
    try:
        with open(os.path.join(repo, "JERICHO", "CONFIG", "rebake.result"), "r", encoding="utf-8") as f:
            for line in f:
                if line.startswith("result="):
                    return line.strip().split("=", 1)[1]
    except OSError:
        pass
    return ""


def find_game_exe(repo):
    if not repo:
        return None
    cands = [os.path.join(repo, n) for n in ("JERICHO.exe", "JERICHO_dev.exe", "JERICHO", "JERICHO_dev")]
    cands += sorted(glob.glob(os.path.join(repo, "src_rebuild", "bin", "*", "JERICHO*.exe")))
    return next((c for c in cands if os.path.isfile(c)), None)


def make_app(repo_root, games_dir):
    import customtkinter as ctk
    from PIL import Image
    ctk.set_appearance_mode("dark")

    def pic(path, max_w, max_h):
        """CTkImage scaled to fit (w, h), or None."""
        try:
            im = Image.open(path).convert("RGBA")
            r = min(max_w / im.width, max_h / im.height)
            return ctk.CTkImage(light_image=im, dark_image=im, size=(max(1, int(im.width * r)), max(1, int(im.height * r))))
        except Exception:
            return None

    class App(ctk.CTk):
        def __init__(self):
            super().__init__(fg_color=BG)
            self.repo, self.games = repo_root, games_dir
            self.title("JERICHO Setup")
            sc = self._get_window_scaling()
            w = int(min(960, self.winfo_screenwidth() / sc - 60))
            h = int(min(720, self.winfo_screenheight() / sc - 110))
            self.geometry("%dx%d" % (w, h))
            self.minsize(min(820, w), min(560, h))
            fams = set(self.tk.call("font", "families"))
            cond = next((f for f in ("Bahnschrift SemiBold Condensed", "Bahnschrift Condensed", "Bahnschrift SemiCondensed", "Arial Narrow") if f in fams), None)
            ui = "Segoe UI" if "Segoe UI" in fams else None
            self.f_head = ctk.CTkFont(family=cond or ui, size=18 if cond else 15, weight="bold")
            self.f_big = ctk.CTkFont(family=cond or ui, size=30 if cond else 24, weight="bold")
            self.f_body = ctk.CTkFont(family=ui, size=13)
            self.f_small = ctk.CTkFont(family=ui, size=12)
            self.q, self.cancel_ev, self.busy = queue.Queue(), threading.Event(), False
            self.prefs_path = os.path.join(repo_root, "JERICHO", "CONFIG", "setup_gui.json") if repo_root else None
            self.after(80, self._poll)
            if self._pref("skip_splash"):
                self.build_main()
            else:
                self.build_splash()

        # ---- preferences / assets ----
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

        def asset(self, base):
            if not self.repo:
                return None
            for e in IMG_EXT:
                p = os.path.join(self.repo, *("JERICHO/CORE/wizard/" + base + e).split("/"))
                if os.path.isfile(p):
                    return p
            return None

        def button(self, parent, text, cmd, primary=False, **kw):
            return ctk.CTkButton(parent, text=text, command=cmd, font=self.f_body, corner_radius=6, height=32,
                                 fg_color=AC if primary else BTN2, hover_color=AC_DK if primary else BTN2_HI,
                                 text_color=INK if primary else TX, text_color_disabled="#6b767e", border_width=0, **kw)

        # ---- splash ----
        def build_splash(self):
            self.splash = f = ctk.CTkFrame(self, fg_color=BG, corner_radius=0)
            f.pack(fill="both", expand=True)
            img = pic(self.asset("panels/splash_panel"), 800, 300) if self.asset("panels/splash_panel") else None
            if img:
                ctk.CTkLabel(f, image=img, text="").pack(pady=(18, 4))
            else:
                ctk.CTkLabel(f, text="JERICHO", font=self.f_big, text_color=TX).pack(pady=(60, 4))
            ctk.CTkLabel(f, text="WELCOME TO JERICHO SETUP", font=self.f_big, text_color=TX).pack(pady=(6, 2))
            ctk.CTkLabel(f, text="Point JERICHO at the Driver games you own. Everything stays on this computer.\n"
                                 "Each game is optional: set up what you have and come back for the rest any time.",
                         font=self.f_body, text_color=MU, justify="center").pack(pady=8)
            ctk.CTkLabel(f, text="Tip: if JERICHO is inside an existing REDRIVER2 folder, download it fresh into a new folder.",
                         font=self.f_small, text_color="#e8c14a").pack(pady=(0, 6))
            self.skip = ctk.BooleanVar(value=False)
            ctk.CTkCheckBox(f, text="Skip this screen next time", variable=self.skip, font=self.f_small, text_color=MU,
                            fg_color=AC, hover_color=AC_DK, checkmark_color=INK, border_color=LINE).pack(pady=4)
            self.button(f, "Get started", self.leave_splash, primary=True, width=160).pack(pady=12)
            ctk.CTkLabel(f, text="v%s" % __version__, font=self.f_small, text_color="#6b767e").pack(side="bottom", pady=6)

        def leave_splash(self):
            if self.skip.get():
                self._set_pref("skip_splash", True)
            self.splash.destroy()
            self.build_main()

        # ---- main ----
        def build_main(self):
            hdr = ctk.CTkFrame(self, fg_color=HDR, corner_radius=0, height=64)
            hdr.pack(fill="x")
            hdr.pack_propagate(False)
            logo = pic(self.asset("logo"), 260, 46) if self.asset("logo") else None
            if logo:
                ctk.CTkLabel(hdr, image=logo, text="").pack(side="left", padx=16)
            else:
                ctk.CTkLabel(hdr, text="JERICHO", font=self.f_big, text_color=TX).pack(side="left", padx=18)
            ctk.CTkLabel(hdr, text="GAME SETUP", font=self.f_head, text_color=AC).pack(side="right", padx=20)
            ctk.CTkFrame(self, fg_color=AC, height=2, corner_radius=0).pack(fill="x")

            bar = ctk.CTkFrame(self, fg_color=HDR, corner_radius=0, height=56)
            bar.pack(side="bottom", fill="x")
            bar.pack_propagate(False)
            self.status = ctk.CTkLabel(bar, text="Games folder: %s" % self.games, font=self.f_small, text_color=MU, anchor="w")
            self.status.pack(side="left", padx=16)
            self.finish_btn = self.button(bar, "Next", self.next_step, primary=True, width=90, state="disabled")
            self.finish_btn.pack(side="right", padx=(6, 16))
            self.cancel_btn = self.button(bar, "Cancel", self.cancel, width=80, state="disabled")
            self.cancel_btn.pack(side="right", padx=4)
            self.log_btn = self.button(bar, "Details", self.toggle_log, width=80)
            self.log_btn.pack(side="right", padx=4)
            self.progress = ctk.CTkProgressBar(bar, width=170, height=10, fg_color=BG, progress_color=AC)
            self.progress.set(0)
            self.progress.pack(side="right", padx=10)

            main = ctk.CTkFrame(self, fg_color=BG, corner_radius=0)
            self.pages = {"games": main}
            self.build_bake_page()
            self.build_done_page()
            self.show_page("games")
            side = pic(self.asset("panels/side_panel"), 200, 460) if self.asset("panels/side_panel") else None
            if side:
                sf = ctk.CTkFrame(main, fg_color=HDR, corner_radius=0, width=220)
                sf.pack(side="left", fill="y")
                ctk.CTkLabel(sf, image=side, text="").pack(padx=10, pady=10, anchor="n")
            body = ctk.CTkFrame(main, fg_color=BG, corner_radius=0)
            body.pack(side="left", fill="both", expand=True)
            ctk.CTkLabel(body, text="YOUR GAMES", font=self.f_head, text_color=TX, anchor="w").pack(fill="x", padx=20, pady=(12, 0))
            ctk.CTkLabel(body, text="Every game is optional. Add a disc image (.cue or .iso) or a folder you already have.",
                         font=self.f_small, text_color=MU, anchor="w").pack(fill="x", padx=20, pady=(0, 6))
            self.list = ctk.CTkScrollableFrame(body, fg_color=BG, corner_radius=0)    # scrolls if the window is short
            self.list.pack(fill="both", expand=True, padx=(12, 6))
            self.cards = {}
            for prof in PROFILES:
                self.build_card(self.list, prof)
            self.logbox = ctk.CTkTextbox(body, height=130, fg_color=HDR, text_color="#cfe9e6", font=("Consolas" if sys.platform == "win32" else "Courier", 12),
                                         corner_radius=6, border_width=1, border_color=LINE)
            self.logbox.configure(state="disabled")
            self.log_shown = False
            # Games left by a previous setup run (GAMES/<GAME> or a root
            # DRIVER2/ folder) are recorded and shown as Ready; the user is
            # not asked to add them again.
            try:
                found = register_existing(self.repo, self.games) if self.repo else []
            except Exception as e:
                found = []
                self.log("note: could not scan for existing games (%s)" % e)
            for g in found:
                where = g.get("external_path") or os.path.join(self.games, BY_ID[g["id"]].folder)
                self.log("found existing %s at %s" % (g["title"], where))
            self.refresh_games()

        def build_card(self, parent, prof):
            card = ctk.CTkFrame(parent, fg_color=CARD, corner_radius=10, border_width=1, border_color=LINE)
            card.pack(fill="x", padx=4, pady=4)
            art = pic(self.asset("boxart/" + BOXART[prof.id]), 72, 72) if self.asset("boxart/" + BOXART[prof.id]) else None
            holder = ctk.CTkFrame(card, fg_color=HDR, corner_radius=8, width=80, height=80)
            holder.pack(side="left", padx=10, pady=8)
            holder.pack_propagate(False)
            if art:
                ctk.CTkLabel(holder, image=art, text="").place(relx=.5, rely=.5, anchor="center")
            else:
                ctk.CTkLabel(holder, text=prof.title, font=self.f_small, text_color=MU, wraplength=80).place(relx=.5, rely=.5, anchor="center")
            mid = ctk.CTkFrame(card, fg_color="transparent")
            mid.pack(side="left", fill="both", expand=True, pady=6, padx=(0, 10))
            ctk.CTkLabel(mid, text=prof.title.upper(), font=self.f_head, text_color=TX, anchor="w").pack(fill="x")
            info = ctk.CTkFrame(mid, fg_color="transparent")
            info.pack(fill="x")
            stat = ctk.CTkLabel(info, text="", font=self.f_body, text_color=MU, anchor="w")
            stat.pack(side="left")
            ctk.CTkLabel(info, text="· " + BLURB[prof.id], font=self.f_small, text_color="#7d8890", anchor="w").pack(side="left", padx=8)
            row = ctk.CTkFrame(mid, fg_color="transparent")
            row.pack(fill="x", pady=(4, 0))
            add = self.button(row, "Add disc…", lambda g=prof.id: self.pick_disc(g), primary=True, width=110)
            fol = self.button(row, "Use a folder…", lambda g=prof.id: self.pick_folder(g), width=120)
            adopt = self.button(row, "Move my %s here" % (prof.legacy_dir or ""), lambda g=prof.id: self.adopt(g), width=150)
            ver = self.button(row, "Verify", lambda g=prof.id: self.verify(g), width=80)
            add.pack(side="left", padx=(0, 6))
            fol.pack(side="left", padx=(0, 6))
            self.cards[prof.id] = {"stat": stat, "add": add, "adopt": adopt, "verify": ver}

        def legacy_folder(self, prof):
            if not prof.legacy_dir or not self.repo:
                return None
            d = os.path.join(self.repo, prof.legacy_dir)
            if not os.path.isdir(d) or load_game(self.games, prof.id):
                return None
            return d      # a link to someone's REDRIVER2 folder counts too: the game nags until it is imported

        def refresh_games(self):
            self.finish_btn.configure(state="normal" if any(load_game(self.games, p.id) for p in PROFILES) else "disabled")
            for prof in PROFILES:
                c = self.cards[prof.id]
                g = load_game(self.games, prof.id)
                if g:
                    if prof.id == "driver2":
                        have = {d.get("disc_no", 0) for d in g["discs"]}
                        detail = (" · disc 1 %s · disc 2 %s" % ("✓" if 1 in have else "(not added)", "✓" if 2 in have else "(not added)")
                                  if have & {1, 2} else " · %d disc(s)" % len(g["discs"]))
                        rel = describe_release(release_of(g))
                        detail += " · " + rel if rel else ""
                    else:
                        detail = " · %d file(s)" % len(g["files"])
                    music = " · %d music track(s)" % len(g["audio"]) if g.get("audio") else ""
                    c["stat"].configure(text="Ready%s%s" % (detail, music), text_color=OK)
                    c["add"].configure(text="Add another disc…" if prof.id == "driver2" else "Add again…", width=140,
                                       fg_color=BTN2, hover_color=BTN2_HI, text_color=TX)
                else:
                    c["stat"].configure(text="Not set up", text_color=MU)
                c["adopt"].pack_forget()
                c["verify"].pack_forget()
                if not g and self.legacy_folder(prof):
                    c["adopt"].pack(side="left", padx=(0, 6))
                if g:
                    c["verify"].pack(side="left", padx=(0, 6))

        def toggle_log(self):
            self.log_shown = not self.log_shown
            if self.log_shown:
                self.logbox.pack(side="bottom", fill="x", padx=16, pady=(0, 10))
            else:
                self.logbox.pack_forget()
            self.log_btn.configure(text="Hide" if self.log_shown else "Details")

        def log(self, line):
            self.logbox.configure(state="normal")
            self.logbox.insert("end", line + "\n")
            self.logbox.see("end")
            self.logbox.configure(state="disabled")

        # ---- steps: games -> first-time bake -> finished ----
        def show_page(self, name):
            for k, f in self.pages.items():
                f.pack_forget()
            self.pages[name].pack(fill="both", expand=True)
            self.page = name
            self.log_btn.configure(state="normal" if name == "games" else "disabled")
            self.finish_btn.pack_forget()
            if name in ("games", "done"):
                self.finish_btn.configure(text="Next" if name == "games" else "Finish", command=self.next_step if name == "games" else self.finish)
                self.finish_btn.pack(side="right", padx=(6, 16), before=self.cancel_btn)
            if name == "bake":
                self.refresh_bake_page()
            if name == "done":
                self.refresh_done_page()

        def next_step(self):
            self.show_page("bake")

        def build_bake_page(self):
            f = ctk.CTkFrame(self, fg_color=BG, corner_radius=0)
            self.pages["bake"] = f
            ctk.CTkLabel(f, text="FIRST-TIME BAKE", font=self.f_big, text_color=TX, anchor="w").pack(fill="x", padx=28, pady=(22, 0))
            self.bake_text = ctk.CTkLabel(f, text="", font=self.f_body, text_color=MU, anchor="w", justify="left", wraplength=760)
            self.bake_text.pack(fill="x", padx=28, pady=(4, 8))
            self.bake_out = ctk.CTkTextbox(f, fg_color=HDR, text_color="#cfe9e6", corner_radius=6, border_width=1, border_color=LINE,
                                           font=("Consolas" if sys.platform == "win32" else "Courier", 12))
            self.bake_out.pack(fill="both", expand=True, padx=28, pady=(0, 8))
            self.bake_out.configure(state="disabled")
            self.bake_status = ctk.CTkLabel(f, text="", font=self.f_body, text_color=MU, anchor="w")
            self.bake_status.pack(fill="x", padx=28)
            row = ctk.CTkFrame(f, fg_color="transparent")
            row.pack(fill="x", padx=28, pady=12)
            self.bake_btn = self.button(row, "Bake now", self.start_bake, primary=True, width=130)
            self.bake_btn.pack(side="left")
            self.skip_btn = self.button(row, "Skip", lambda: self.show_page("done"), width=130)
            self.skip_btn.pack(side="left", padx=8)
            self.baked = ""            # "", "ok", "failed", "skipped"

        def refresh_bake_page(self):
            have2, have1 = load_game(self.games, "driver2"), load_game(self.games, "driver1")
            can = bool(have2) and bake_script(self.repo) is not None
            if not bake_script(self.repo):
                why = "The bake script (BAKE_D1_CARS) was not found beside JERICHO, so it can't run from here."
            elif not have2:
                why = "The bake needs Driver 2 set up. Go back and add it, or skip for now."
            else:
                why = ("The bake builds the Driver 1 cars and the Jericho ped from your games. It takes a few minutes and only needs doing once"
                       "%s. You can also run BAKE_D1_CARS yourself later." % ("" if have1 else "; without Driver 1 it will build the ped only"))
            self.bake_text.configure(text="Do this once so the Driver 1 cars show up in game.\n" + why)
            if self.baked != "ok":
                self.bake_btn.configure(state="normal" if can and not self.busy else "disabled")

        def start_bake(self):
            if self.busy:
                return
            script = bake_script(self.repo)
            self.busy = True
            self.baked = ""
            self.cancel_btn.configure(state="normal")
            self.bake_btn.configure(state="disabled")
            self.skip_btn.configure(state="disabled")
            self.bake_status.configure(text="Baking… please keep this window open.", text_color=MU)
            self.progress.configure(mode="indeterminate")
            self.progress.start()
            self.log("> %s" % os.path.basename(script))
            cmd = script_cmd(script)
            # Same user and the install folder as cwd. The bat also cds to
            # its own directory; the bake then resolves GAMES/<GAME> in
            # Python so it does not depend on a root junction or on `if exist`.
            env = os.environ.copy()
            if self.games:
                env["JERICHO_GAMES_DIR"] = self.games
            if self.repo:
                for g in list_games(self.games):
                    try:
                        publish_game(self.games, g, self.repo, mode="link")  # never copy the game on Bake now
                    except SetupError:
                        pass

            def work():
                try:
                    kw = {"creationflags": 0x08000000} if sys.platform == "win32" else {}
                    self.proc = subprocess.Popen(cmd, cwd=self.repo, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                                 stderr=subprocess.STDOUT, text=True, errors="replace", **kw)
                    for line in self.proc.stdout:
                        self.q.put(("bakeline", line.rstrip("\r\n"), None))
                    self.q.put(("bakedone", self.proc.wait(), None))
                except OSError as e:
                    self.q.put(("bakeline", "could not start the bake: %s" % e, None))
                    self.q.put(("bakedone", -1, None))
            threading.Thread(target=work, daemon=True).start()

        def bake_finished(self, rc):
            self.busy = False
            self.progress.stop()
            self.progress.configure(mode="determinate")
            self.cancel_btn.configure(state="disabled")
            self.skip_btn.configure(state="normal")
            res = bake_result(self.repo) if rc == 0 else "failed"
            if self.cancel_ev.is_set():
                self.progress.set(0)
                self.baked = ""
                self.bake_status.configure(text="Stopped. You can try again or skip.", text_color=MU)
                self.bake_btn.configure(text="Bake now", state="normal")
                return
            if rc == 0 and res in ("ok", ""):
                self.baked = "ok"
                self.progress.set(1)
                self.bake_status.configure(text="Bake finished.", text_color=OK)
                self.bake_btn.pack_forget()
                self.skip_btn.configure(text="Continue", fg_color=AC, hover_color=AC_DK, text_color=INK)
            elif rc == 0 and res.startswith("skipped"):
                self.baked = "skipped"
                self.progress.set(0)
                self.bake_status.configure(text="The bake skipped the Driver 1 cars (no Driver 1 data found). The ped was still built.", text_color="#e8c14a")
                self.bake_btn.configure(text="Bake again", state="normal")
            else:
                self.baked = "failed"
                self.progress.set(0)
                self.bake_status.configure(text="The bake did not finish. Read the text above, fix it, and try again, or skip and run BAKE_D1_CARS later.", text_color="#ff7b7b")
                self.bake_btn.configure(text="Try again", state="normal")
            self.log("bake: %s" % (self.baked or "stopped"))

        def build_done_page(self):
            f = ctk.CTkFrame(self, fg_color=BG, corner_radius=0)
            self.pages["done"] = f
            ctk.CTkLabel(f, text="YOU'VE FINISHED THE SETUP", font=self.f_big, text_color=TX).pack(pady=(70, 6))
            self.done_text = ctk.CTkLabel(f, text="", font=self.f_body, text_color=MU, justify="center", wraplength=640)
            self.done_text.pack(pady=10)
            self.launch = ctk.BooleanVar(value=True)
            self.launch_cb = ctk.CTkCheckBox(f, text="Start JERICHO when I click Finish", variable=self.launch, font=self.f_body, text_color=TX,
                                             fg_color=AC, hover_color=AC_DK, checkmark_color=INK, border_color=LINE)
            self.launch_cb.pack(pady=(18, 6))
            self.tabbed = ctk.BooleanVar(value=True)
            self.tabbed_cb = ctk.CTkCheckBox(f, text="Use the updated (tabbed) pause menu  -  untick for the original", variable=self.tabbed,
                                             font=self.f_body, text_color=TX, fg_color=AC, hover_color=AC_DK, checkmark_color=INK, border_color=LINE)
            self.tabbed_cb.pack(pady=6)

        def refresh_done_page(self):
            ready = [p.title for p in PROFILES if load_game(self.games, p.id)]
            todo = [p.title for p in PROFILES if p.id in ("driver2", "driver1") and not load_game(self.games, p.id)]
            msg = "Ready: %s." % (", ".join(ready) or "nothing yet")
            if todo:
                msg += "\nNot set up (optional): %s. Run setup again any time." % ", ".join(todo)
            msg += "\nBake: %s." % {"ok": "done", "failed": "did not finish (run BAKE_D1_CARS later)", "skipped": "partly skipped"}.get(self.baked, "skipped for now (run BAKE_D1_CARS when you like)")
            self.done_text.configure(text=msg)
            cur = get_value(self.jericho_ini(), "tabbed_pause")      # keep an earlier choice; unset = the updated menu
            self.tabbed.set(cur not in ("0", "false", "off", "no"))
            exe = find_game_exe(self.repo)
            if exe:
                self.launch_cb.configure(state="normal")
            else:
                self.launch.set(False)
                self.launch_cb.configure(state="disabled", text="Start JERICHO (JERICHO.exe was not found beside this folder)")

        def jericho_ini(self):
            return os.path.join(self.repo or "", "JERICHO", "CONFIG", "jericho.ini")

        def finish(self):
            if self.repo:                      # the same key as Pause > JERICHO > JERICHO Settings > Tabbed pause menu
                try:
                    set_value(self.jericho_ini(), "tabbed_pause", "1" if self.tabbed.get() else "0")
                except OSError as e:
                    messagebox.showerror("JERICHO setup", "Could not save the pause menu choice (%s). You can change it in-game under JERICHO Settings." % (e.strerror or e))
            exe = find_game_exe(self.repo)
            if self.launch.get() and exe:
                try:
                    kw = {"creationflags": 0x00000008} if sys.platform == "win32" else {"start_new_session": True}
                    subprocess.Popen([exe], cwd=os.path.dirname(exe), **kw)
                except OSError as e:
                    messagebox.showerror("JERICHO setup", "Could not start JERICHO (%s).\nStart it yourself from %s." % (e.strerror or e, exe))
                    return
            self.destroy()

        # ---- actions ----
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

        # ---- background work ----
        def run(self, cli, fn, game=None):
            if self.busy:
                return
            self.busy = True
            self.cancel_ev.clear()
            self.cancel_btn.configure(state="normal")
            self.progress.set(0)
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
                except Exception as e:                  # never leave the window stuck
                    self.q.put(("error", SetupError("something unexpected went wrong (%s)." % e, "this is a bug in the setup tool.",
                                                     "open Details, copy the text, and report it."), game))
            threading.Thread(target=work, daemon=True).start()

        def cancel(self):
            self.cancel_ev.set()
            proc = getattr(self, "proc", None)
            if self.page == "bake" and proc and proc.poll() is None:
                proc.terminate()
            self.status.configure(text="Stopping… nothing half-finished is kept.")

        def _poll(self):
            try:
                while True:
                    ev = self.q.get_nowait()
                    if ev[0] == "progress":
                        if ev[2]:
                            self.progress.set(min(1.0, ev[1] / float(ev[2])))
                    elif ev[0] == "bakeline":
                        self.bake_out.configure(state="normal")
                        self.bake_out.insert("end", ev[1] + "\n")
                        self.bake_out.see("end")
                        self.bake_out.configure(state="disabled")
                    elif ev[0] == "bakedone":
                        self.bake_finished(ev[1])
                    else:
                        self._finish(*ev)
            except queue.Empty:
                pass
            self.after(80, self._poll)

        def _finish(self, kind, payload, game):
            self.busy = False
            self.cancel_btn.configure(state="disabled")
            if kind == "done":
                self.progress.set(1)
                if isinstance(payload, tuple) and payload[0] == "verify":
                    bad = payload[1]
                    self.log("verify %s: %s" % (game, "ok" if not bad else "%d problem(s)" % len(bad)))
                    for b in bad[:30]:
                        self.log("    " + b)
                    self.status.configure(text="All files verified." if not bad else "%d file(s) need attention. See Details." % len(bad))
                    if bad and not self.log_shown:
                        self.toggle_log()
                else:
                    self.log("done: %s" % payload["title"])
                    self.status.configure(text="%s is ready." % payload["title"])
                    if self.repo:
                        # The game reads DRIVER2/ beside the exe, not GAMES/. If this step fails the
                        # game says "not set up" forever, so the player must see it, not just the log.
                        try:
                            self.log("publish: %s" % publish_game(self.games, payload, self.repo))
                            if not published_ok(self.repo, payload):
                                self.status.configure(text="%s is installed, but the game cannot use it yet." % payload["title"])
                                self.log("note: the game folder is missing files the game checks for (Driver 2 needs disc 1: DATA and GFX).")
                        except (SetupError, OSError) as e:
                            what = e.what if isinstance(e, SetupError) else "could not link the game folder (%s)" % (e.strerror or e)
                            todo = e.todo if isinstance(e, SetupError) else "run setup again, or run: jericho_setup.py publish"
                            self.log("publish failed: " + what)
                            self.status.configure(text="Installed, but JERICHO cannot see it yet.")
                            messagebox.showwarning("JERICHO setup", "%s was installed, but JERICHO could not be pointed at it, so the game would still say it is not set up.\n\n%s\n\nWhat to do: %s" % (payload["title"], what, todo))
            elif kind == "cancelled":
                self.progress.set(0)
                self.log("cancelled")
                self.status.configure(text="Cancelled. Nothing was changed.")
            else:
                self.progress.set(0)
                self.log(payload.render())
                self.status.configure(text="That didn't work.")
                messagebox.showerror("JERICHO setup", "%s\n\nLikely cause: %s\n\nWhat to do: %s" % (payload.what, payload.cause, payload.todo))
            self.refresh_games()

    return App()


def run(games_dir=None, repo_root=None):
    from .reqs import ensure as ensure_reqs
    ensure_reqs()
    if not ensure_customtkinter():
        raise ImportError("customtkinter")
    repo = repo_root or find_repo_root()
    games = games_dir or default_games_dir(repo)
    from .preflight import preflight
    problems = preflight(repo, games)
    if problems:       # tell a non-technical player before anything is extracted into the wrong place
        try:
            import tkinter
            root = tkinter.Tk(); root.withdraw()
            messagebox.showwarning("JERICHO setup", "\n\n".join("%s\n   %s" % p for p in problems) + "\n\nYou can continue, but fixing this first avoids problems.")
            root.destroy()
        except Exception:
            pass
    if repo:
        heal_published(games, repo)      # installed earlier but never linked: fix it before the player sees a card
    make_app(repo, games).mainloop()
