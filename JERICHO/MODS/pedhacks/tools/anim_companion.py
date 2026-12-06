#!/usr/bin/env python3
"""JERICHO pedhacks anim companion (stdlib only: tkinter).

A small control window for the in-game clip player. It talks to the game through two
files in JERICHO/MODS/pedhacks/anims/ (no network port is opened):

    _cmd.json     companion -> game   one command; the game polls ~3x/second and deletes it
    _status.json  game -> companion   clip list, what is playing, frame, ragdoll state

Run:   python anim_companion.py [path-to-anims-folder]
Default folder: ../anims next to this script (the repo copy a dev build reads).
Protocol: see docs/ANIM_CLIPS.md.
"""
import json
import os
import sys
import time
import tkinter as tk
from tkinter import ttk

HERE = os.path.dirname(os.path.abspath(__file__))
ANIMS = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.join(HERE, "..", "anims")
CMD = os.path.join(ANIMS, "_cmd.json")
STATUS = os.path.join(ANIMS, "_status.json")


class App:
    def __init__(self, root):
        self.root = root
        self.next_id = int(time.time()) % 1000000
        self.clips = []
        self.last_status_time = 0.0
        root.title("JERICHO anim companion")
        root.geometry("460x560")

        self.state = tk.StringVar(value="waiting for the game...")
        ttk.Label(root, textvariable=self.state, wraplength=440, justify="left").pack(fill="x", padx=8, pady=6)

        frame = ttk.Frame(root)
        frame.pack(fill="both", expand=True, padx=8)
        self.list = tk.Listbox(frame, exportselection=False, activestyle="dotbox")
        sb = ttk.Scrollbar(frame, command=self.list.yview)
        self.list.config(yscrollcommand=sb.set)
        self.list.pack(side="left", fill="both", expand=True)
        sb.pack(side="right", fill="y")
        self.list.bind("<Double-Button-1>", lambda e: self.play())

        row = ttk.Frame(root)
        row.pack(fill="x", padx=8, pady=4)
        ttk.Button(row, text="Play", command=self.play).pack(side="left", padx=2)
        ttk.Button(row, text="Stop", command=lambda: self.send({"cmd": "stop"})).pack(side="left", padx=2)
        ttk.Button(row, text="Reload clips", command=lambda: self.send({"cmd": "reload"})).pack(side="left", padx=2)
        ttk.Button(row, text="Dump stock clips", command=lambda: self.send({"cmd": "dump"})).pack(side="left", padx=2)

        row2 = ttk.Frame(root)
        row2.pack(fill="x", padx=8, pady=4)
        self.loop = tk.BooleanVar(value=False)
        ttk.Checkbutton(row2, text="Loop", variable=self.loop).pack(side="left")
        ttk.Label(row2, text="  Speed").pack(side="left")
        self.speed = tk.DoubleVar(value=1.0)
        ttk.Scale(row2, from_=0.25, to=3.0, variable=self.speed, command=self.on_speed).pack(side="left", fill="x", expand=True, padx=4)
        self.speed_lbl = ttk.Label(row2, text="1.00x", width=6)
        self.speed_lbl.pack(side="left")

        box = ttk.LabelFrame(root, text="Ragdoll")
        box.pack(fill="x", padx=8, pady=6)
        ttk.Button(box, text="Toggle", command=lambda: self.send({"cmd": "ragdoll", "arg": "toggle"})).grid(row=0, column=0, padx=2, pady=2)
        ttk.Button(box, text="Bail (on foot)", command=lambda: self.send({"cmd": "bail"})).grid(row=0, column=1, padx=2)
        for i, (lbl, arg) in enumerate([("Push fwd", "fwd"), ("back", "back"), ("left", "left"), ("right", "right"), ("up", "up"), ("spin", "spin")]):
            ttk.Button(box, text=lbl, width=8, command=lambda a=arg: self.send({"cmd": "push", "arg": a})).grid(row=1, column=i % 6, padx=1, pady=2)

        self.msg = tk.StringVar(value="folder: " + os.path.normpath(ANIMS))
        ttk.Label(root, textvariable=self.msg, wraplength=440, foreground="#666").pack(fill="x", padx=8, pady=4)
        self.poll()

    def on_speed(self, _v):
        self.speed_lbl.config(text="%.2fx" % self.speed.get())

    def selected_name(self):
        sel = self.list.curselection()
        if sel and sel[0] < len(self.clips):
            return self.clips[sel[0]]
        return None

    def play(self):
        name = self.selected_name()
        if name is None:
            self.msg.set("select a clip first")
            return
        self.send({"cmd": "play", "name": name, "loop": bool(self.loop.get()), "speed": round(self.speed.get(), 2)})

    def send(self, cmd):
        if os.path.exists(CMD):
            self.msg.set("game has not picked up the previous command yet (is it running, in a level?)")
            return
        self.next_id += 1
        cmd["id"] = self.next_id
        try:
            os.makedirs(ANIMS, exist_ok=True)
            tmp = CMD + ".tmp"
            with open(tmp, "w") as f:
                json.dump(cmd, f)
            os.replace(tmp, CMD)  # atomic: the game never sees a half-written file
            self.msg.set("sent: " + json.dumps(cmd))
        except OSError as e:
            self.msg.set("cannot write command: %s" % e)

    def poll(self):
        try:
            with open(STATUS, "r") as f:
                st = json.load(f)
            names = [c["name"] for c in st.get("clips", [])]
            if names != self.clips:
                keep = self.selected_name()
                self.clips = names
                self.list.delete(0, "end")
                for c in st.get("clips", []):
                    self.list.insert("end", "%s   (%d fr @ %g fps)" % (c["name"], c["frames"], c["fps"]))
                if keep in names:
                    self.list.selection_set(names.index(keep))
                elif names:
                    self.list.selection_set(min(max(st.get("selected", 0), 0), len(names) - 1))
            age = time.time() - os.path.getmtime(STATUS)
            play = st.get("playing")
            line = "playing: %s  frame %d/%d%s  loop=%s speed=%.2f" % (
                play, st.get("frame", 0), st.get("frames", 0), " (ending)" if st.get("ending") else "",
                bool(st.get("loop")), st.get("speed", 1.0)) if play else "idle"
            line += "\nragdoll: %s    tick %s    status %.0fs old%s" % (
                "ON" if st.get("ragdoll") else "off", st.get("tick"), age, "  (game paused/closed?)" if age > 5 else "")
            self.state.set(line)
        except (OSError, ValueError):
            self.state.set("waiting for %s ..." % os.path.normpath(STATUS))
        self.root.after(250, self.poll)


if __name__ == "__main__":
    r = tk.Tk()
    App(r)
    r.mainloop()
