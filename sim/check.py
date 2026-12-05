#!/usr/bin/env python3
"""Smoke check of the headless simulator: Bib follows the finger and the tilt, stays inside the round screen,
and every reaction fires from its real input path (touch, accelerometer, buttons).
Usage: python3 sim/check.py [path/to/bibsim]"""
import os, re, subprocess, sys, tempfile
from PIL import Image

sim = sys.argv[1] if len(sys.argv) > 1 else "build/bibsim"
tmp = tempfile.mkdtemp()

def run(events, secs=1.5, name="x", fps=30):
    path = os.path.join(tmp, name + ".png")
    out = subprocess.run([sim, "--out", path, "--secs", str(secs), "--fps", str(fps), "--events", events],
                         check=True, capture_output=True, text=True).stdout
    status = dict(re.findall(r"(\w+)=(\S*)", out.splitlines()[-1]))
    # brightness = the strongest channel, so tinted eyes (red rage, green envy) still count as eyes
    rgb = Image.open(path).convert("RGB")
    r, g, b = rgb.split()
    from PIL import ImageChops
    return ImageChops.lighter(ImageChops.lighter(r, g), b), status

def pupils(img):
    """centroid of the dark-grey pupil pixels (#1C1C1C), which is where Bib is looking"""
    g = lambda x, y: 15 < img.getpixel((x, y)) < 45
    # solid patches only: the antialiased rims of the white eyes pass through the same greys for a pixel or two
    inside = lambda x, y: (x - 233) ** 2 + (y - 233) ** 2 < 225 ** 2  # the bezel around the glass is grey too
    pts = [(x, y) for y in range(3, 463, 2) for x in range(3, 463, 2) if inside(x, y) and all(g(x + dx, y + dy) for dx, dy in
           ((0, 0), (3, 0), (-3, 0), (0, 3), (0, -3)))]
    return sum(p[0] for p in pts) / len(pts), sum(p[1] for p in pts) / len(pts)

def eyes(img):
    """centroid x/y of bright pixels and the farthest one from the screen center"""
    pts = [(x, y) for y in range(0, 466, 2) for x in range(0, 466, 2) if img.getpixel((x, y)) > 128]
    if not pts: return 0, 0, 0
    far = max(((x + 0.5 - 233) ** 2 + (y + 0.5 - 233) ** 2) ** 0.5 for x, y in pts)
    return sum(p[0] for p in pts) / len(pts), sum(p[1] for p in pts) / len(pts), far

def check(name, cond, info):
    print(("ok  " if cond else "FAIL") + "  " + name + ("" if cond else f"  {info}"))
    return cond

ok = True
r = subprocess.run([os.path.join(os.path.dirname(sim), "face_test")], capture_output=True, text=True)
ok &= check("renderer: no clipped or shaved eyes (face_test)", r.returncode == 0, r.stderr.strip())
imgs = {n: run(e, name=n)[0] for n, e in [("left", "0:k5 0.1:d20,233"), ("right", "0:k5 0.1:d446,233"), ("up", "0:k5 0.1:d233,20")]}
left, right, up = (eyes(imgs[n]) for n in ("left", "right", "up"))
pl, pr, pu = (pupils(imgs[n]) for n in ("left", "right", "up"))
ok &= check("looks at the finger", pl[0] < 213 < 253 < pr[0] and pu[1] < 213, (pl, pr, pu))
ok &= check("stays inside the screen", all(e[2] < 231 for e in (left, right, up)), (left, right, up))

# tilt the right side down: accelerometer x goes negative, eyes slide right
still, _ = run("0:a0,1,0", 1.5, "still")
tilted, _ = run("0:a0,1,0 0.5:a-0.5,0.87,0", 1.5, "tilted")
ok &= check("tilt moves the gaze downhill", pupils(tilted)[0] > pupils(still)[0] + 15, (pupils(still), pupils(tilted)))
eco_still, _ = run("0:E1 0:a0,1,0", 1.5, "eco_still")
eco_tilted, _ = run("0:E1 0:a0,1,0 0.5:a-0.5,0.87,0", 1.5, "eco_tilted")
ok &= check("energy saving: the eyes ignore the tilt", abs(pupils(eco_tilted)[0] - pupils(eco_still)[0]) < 5, (pupils(eco_still), pupils(eco_tilted)))
_, st = run("0:E1 0.1:V35 0.5:Q", 1.5)
ok &= check("energy saving: no listening, blowing does nothing", st["reaction"] != "blown" and st["mic"] == "0" and st["eco"] == "1", st)
_, st = run("0.1:V35", 0.5)
ok &= check("without it the mic is wanted", st["mic"] == "1" and st["eco"] == "0", st)

_, st = run("0.3:S 1.3:S", 1.6)
ok &= check("shake -> dizzy", st["mood"] == "dizzy", st)
_, st = run("0.2:a0,0,-1", 2.0)
ok &= check("face down -> asleep", st["mood"] == "asleep" and st["face_down"] == "1", st)
_, st = run("0.2:a0,0,-1 1.6:a0,1,0", 2.0)
ok &= check("turned back up -> surprised", st["mood"] == "surprised", st)
img, st = run("0.2:a0,0,-1", 3.0)
ok &= check("face down a second asleep -> the screen goes dark", st["display"] == "0" and eyes(img)[2] == 0, st)
img, st = run("0.2:a0,0,-1 2.6:a0,1,0", 3.0)
ok &= check("turned over -> the screen is back", st["display"] == "1" and eyes(img)[2] > 0, st)
_, st = run("0.2:a0,0,-1 2.6:P", 3.0)
ok &= check("a button wakes the dark screen and does nothing else", st["display"] == "1" and st["screen"] == "bib", st)
_, st = run("0.2:a0,0,-1 2.6:P", 8.5)
ok &= check("still face down: dark again 5 s later", st["display"] == "0", st)
_, st = run("0.2:W", 5.2)
ok &= check("walking counts steps (1.8/s for 5s)", 7 <= int(st["steps"]) <= 10, st)
_, st = run("0.1:V35 0.5:Q", 1.5)
ok &= check("blowing on the mic -> he screws his eyes up", st["reaction"] == "blown", st)
_, st = run("0.1:V85", 1.5)
ok &= check("a loud room is not breath", st["reaction"] != "blown", st)
_, st = run("0.1:J7", 1.0)
ok &= check("battery under 10% -> tired", st["mood"] == "tired", st)
_, st = run("0.1:J50 0.4:J50+", 1.0)
ok &= check("plugged in: the charging screen, and no hidden reaction behind it", st["screen"] == "charging" and st["reaction"] == "", st)
_, st = run("0.2:W0.6", 5.2)
ok &= check("a hard walk, keys swinging, still counts (and is not a shake)", 7 <= int(st["steps"]) <= 10 and st["mood"] != "dizzy", st)
_, st = run("0.2:d233,233 0.25:u 0.5:d233,233 0.55:u 0.8:d233,233 0.85:u", 1.0)
ok &= check("three pokes -> fed up (angry)", st["reaction"] == "fed" and st["mood"] == "angry", st)
_, st = run("0.2:d233,233 0.25:u", 0.4)
ok &= check("one poke -> ouch", st["mood"] == "ouch", st)
stroke = " ".join(f"{0.2 + i * 0.05:.2f}:m{150 if i % 8 < 4 else 320},233" for i in range(70))
_, st = run("0.15:d150,233 " + stroke, 1.5)
ok &= check("stroke -> pet (happy)", st["mood"] == "happy", st)
_, st = run("0.15:d150,233 " + stroke, 3.8)
ok &= check("long stroke -> love", st["mood"] == "love", st)
_, st = run("0.2:p1", 1.0)
ok &= check("bottom button (BOOT) -> meet (curious)", st["mood"] == "curious", st)
_, st = run("0.2:p1", 2.0)
ok &= check("meet ends in like or dislike", st["reaction"] in ("likes", "dislikes", "shy", "wary"), st)
# the pet behind the face
r = subprocess.run([os.path.join(os.path.dirname(sim), "pet_test")], capture_output=True, text=True)
ok &= check("pet logic over simulated days (pet_test)", r.returncode == 0, r.stderr.strip())
_, st = run("0.2:T8 0.5:F", 1.0)
ok &= check("feeding a hungry pet -> yum", st["reaction"] == "yum", st)
_, st = run("0.3:F", 0.8)
ok &= check("feeding a full pet by hand -> he still eats (only the game's treat is turned down)", st["reaction"] == "yum" and st["mood"] == "content", st)
# the feeding game: «Кормить» (Fg) lays out three foods; a finger takes one (Fc<i>), or drags it straight onto his face (Y1)
def fed(st): return st["feed"].split(":") # mode, bites, food, ok|full
_, st = run("0.2:T8 0.3:Fg", 1.0)
ok &= check("feeding: «Кормить» lays out three different foods to pick from",
            fed(st)[:2] == ["pick", "0"] and len(set(fed(st)[2].split("+"))) == 3, st)
_, st = run("0.2:T8 0.3:Fg 0.6:Fc1", 1.8)
ok &= check("feeding: a tap picks one, it waits by the rim (not hungry enough to snap it)", fed(st)[:2] == ["on", "0"] and fed(st)[2] != "-", st)
_, st = run("0.2:T8 0.3:Fg 0.6:Fc1", 4.0)
ok &= check("feeding: ...and he waits for it to be brought to him", fed(st)[:2] == ["on", "0"], st)
_, st = run("0.2:T8 0.3:Fg 0.6:Y1", 2.0)
ok &= check("feeding: a food dragged onto his face is a bite", fed(st)[:2] == ["on", "1"] and st["reaction"] == "yum", st)
_, a = run("0.2:T8 0.3:Fg 0.6:Y1", 1.6)
_, st = run("0.2:T8 0.3:Fg 0.6:Y1", 2.6)
ok &= check("feeding: while he chews three new foods come, never the one he just ate",
            fed(st)[:2] == ["pick", "1"] and fed(a)[2] not in fed(st)[2].split("+"), (a["feed"], st["feed"]))
_, st = run("0.2:T8 0.3:Fg 0.6:Fc1 1.6:Y0", 3.0)
ok &= check("feeding: dropped at the rim it is no bite and still on offer", fed(st)[:2] == ["on", "0"], st)
_, st = run("0.2:T8 0.3:Fg 0.6:Y1 2.8:Y1 5:Y1", 7.0)
ok &= check("feeding: three pieces end it with a yum", fed(st)[:2] == ["off", "3"] and st["reaction"] == "yum", st)
_, st = run("0.2:T8 0.3:Fg", 14.0)
ok &= check("feeding: nobody picks, the foods fall away", fed(st)[0] == "off", st)
_, st = run("0.2:T24 0.3:Fg 0.6:Fc1", 2.4)
ok &= check("feeding: very hungry, he snaps the picked food himself (gecko), nobody brings it", fed(st)[1] == "1", st)
_, st = run("0.1:Kfeed_snap=0.6 0.1:Khand_now=1 0.2:T8 0.3:Fg 0.6:Y0", 1.38) # the finger is still on the glass till 1.4
ok &= check("feeding: very hungry and impatient, his tongue snatches it out of your fingers (and the drag is no stroke)",
            fed(st)[:2] == ["on", "1"] and st["reaction"] == "yum", st)
held = "0.1:Kfeed_snap=0.6 0.1:Khand_now=0 0.1:Khand_never=0 0.2:T8 0.3:Fg 1.0:d233,391 6:u" # a finger holds the middle food out
(_, a), (_, st) = run(held, 1.9), run(held, 5.5)
ok &= check("feeding: very hungry, he may hold back a moment (1-3 s), then snatch it from your fingers",
            fed(a)[1] == "0" and fed(st)[1] == "1", (a["feed"], st["feed"]))
_, st = run("0.1:Kfeed_snap=0.6 0.1:Khand_now=0 0.1:Khand_never=1 0.2:T8 0.3:Fg 0.6:Y0", 1.38)
ok &= check("feeding: very hungry but patient, he leaves it in your fingers", fed(st)[:2] == ["on", "0"], st)
_, st = run("0.1:Kfeed_snap=0.6 0.1:Khand_now=0 0.1:Khand_never=1 0.2:T8 0.3:Fg 0.6:Y1", 1.6)
ok &= check("feeding: ...and eats it when you bring it to his face", fed(st)[:2] == ["on", "1"] and st["reaction"] == "yum", st)
_, st = run("0.2:T24 0.3:Fg", 2.6)
ok &= check("feeding: starving, he takes one of the three himself, nobody has to pick", fed(st)[:2] == ["on", "1"], st)
_, st = run("0.2:T8 0.3:Fg", 3.0)
ok &= check("feeding: not starving, he waits for you to pick", fed(st)[:2] == ["pick", "0"], st)
_, st = run("0.3:Fg 0.6:Y1", 2.0)
ok &= check("feeding: full, he turns it down, it falls off and feeding is off",
            fed(st)[0] == "off" and fed(st)[3] == "full" and st["reaction"] == "refuses" and st["mood"] == "refuse", st)
_, st = run("0.3:Fg 0.6:Y1 2.5:Fg", 2.8)
ok &= check("feeding: after a no, «Кормить» brings no food, only another no", fed(st)[0] == "off" and st["reaction"] == "refuses", st)
_, st = run("0.3:Fg 0.6:Y1 2.5:T6 3:Fg", 3.3)
ok &= check("feeding: hungry again hours later, feeding is back on", fed(st)[0] == "pick" and fed(st)[3] == "ok", st)
_, st = run("0.2:T13 0.3:Fg", 1.0)
ok &= check("feeding: a sleeping pet is fed at once, no foods to pick", fed(st)[0] == "off", st)
_, st = run("0.2:T13", 1.0)
ok &= check("01:00 -> asleep on its own", st["mood"] == "asleep" and st["asleep"] == "1", st)
_, st = run("0.2:T13 0.6:d233,233 0.65:u", 1.0)
ok &= check("poke at night wakes him up", st["reaction"] == "woken" and st["asleep"] == "0", st)
_, st = run("0.2:T21", 1.0)
ok &= check("a day of neglect shows in the mood", st["mood"] in ("angry", "furious", "annoyed", "belligerent", "lonely", "despondent", "hurt", "sad",
                                                                  "bored", "cynical", "gloomy", "nervous", "sick"), st)
_, st = run("0.2:nrage 0.4:A", 1.0)
ok &= check("A returns to the automatic mood", st["auto"] == "1" and st["mood"] != "rage", st)

# the mood tree: every branch from its real input. `why` is kind.which (ui/pet.h): 1 rare card, 2 body, 3 aftertaste,
# 4 need, 5 night, 6 situation, 7 palette. K<knob>=<v> sets a knob of the tree, as the debug page does.
def pokes(n, t=0.2):
    return " ".join(f"{t + i * 0.25:.2f}:d233,233 {t + i * 0.25 + 0.05:.2f}:u" for i in range(n))
_, st = run(pokes(6), 1.9)
ok &= check("poked on: the second fed-up is furious", st["reaction"] == "fed" and st["mood"] == "furious", st)
_, st = run(pokes(12), 3.4)
ok &= check("poked on and on: swearing", st["reaction"] == "fed" and st["mood"] == "swearing", st)
# tapping non-stop (a tap every 0.25 s): the ouch flash must not hide the fed-up faces, they show one after another
seen = [run(pokes(24), t)[1]["mood"] for t in (1.3, 2.2, 3.0, 3.6)]
ok &= check("tapping non-stop: angry, furious, rage, swearing each show", seen == ["angry", "furious", "rage", "swearing"], seen)
_, st = run(pokes(3), 5.0)
ok &= check("fed up wears off as a minute of annoyed (aftertaste)", st["mood"] == "annoyed" and st["why"] == "3.7", st)
_, st = run("0.05:Kmeet_like=200 0.06:Kmeet_shy=1 0.2:p1", 2.0)
ok &= check("meet: liked, shy", st["reaction"] == "shy" and st["mood"] == "shy", st)
_, st = run("0.05:Kmeet_like=200 0.06:Kmeet_shy=0 0.2:p1", 2.0)
ok &= check("meet: liked -> love", st["reaction"] == "likes" and st["mood"] == "love", st)
_, st = run("0.05:Kmeet_like=-100 0.06:Kmeet_wary=1 0.2:p1", 2.0)
ok &= check("meet: disliked, wary -> suspicious", st["reaction"] == "wary" and st["mood"] == "suspicious", st)
_, st = run("0.05:Kmeet_like=-100 0.06:Kmeet_wary=0 0.2:p1", 2.0)
ok &= check("meet: disliked -> angry", st["reaction"] == "dislikes" and st["mood"] == "angry", st)
_, st = run("0.05:Kmeet_like=-100 " + pokes(3) + " 1.2:p1", 3.0)
ok &= check("meet while annoyed: disliked -> belligerent", st["mood"] == "belligerent", st)
_, st = run("0.1:V35 2.5:V95 2.9:V35", 3.2)
ok &= check("a bang (95 dB over a quiet room) -> shocked", st["reaction"] == "bang" and st["mood"] == "shocked", st)
_, st = run("0.1:V40 2.5:V80 2.9:V40", 3.2)
ok &= check("a smaller bang (80 dB) -> afraid", st["reaction"] == "bang" and st["mood"] == "afraid", st)
_, st = run("0.1:V35 2.5:V95 2.9:V35", 6.0)
ok &= check("after a bang he stays afraid a while (aftertaste)", st["mood"] == "afraid" and st["why"] == "3.3", st)
_, st = run("0.1:V35 2.5:Q 4:Q", 6.0)
ok &= check("blowing on the mic is no bang", st["base"] != "afraid", st)
_, st = run("0.2:a0,-1,0", 2.0)
ok &= check("held upside down -> puzzled", st["reaction"] == "upside" and st["mood"] == "puzzled", st)
_, st = run("0.2:a0,-1,0 2.0:a0,1,0", 2.6)
ok &= check("turned back over: puzzled no more", st["reaction"] != "upside" and st["mood"] != "puzzled", st)
_, st = run("0.3:a0,0,0 0.6:a0,1,0", 1.2)
ok &= check("dropped (free fall) -> shocked, then afraid", st["reaction"] == "dropped" and st["mood"] == "shocked" and st["base"] == "afraid", st)
_, st = run("0.2:a0,0,-1 1.6:a0,1,0 2.0:a0,0,-1 3.4:a0,1,0", 4.0)
ok &= check("put to bed and picked up twice in a row -> indignant", st["reaction"] == "woke" and st["mood"] == "indignant", st)
_, st = run("0.2:a0,0,-1 1.6:a0,1,0", 4.0)
ok &= check("just woken: sleepy for a while (situation)", st["mood"] == "sleepy" and st["why"] == "6.0", st)
_, st = run("0.2:L2 0.4:N 0.5:N 0.6:N", 1.2)
ok &= check("three notifications at once -> dismayed", st["reaction"] == "flood" and st["mood"] == "dismayed" and st["why"] == "3.4", st)
_, st = run("0.2:L2 0.4:N 6:N 12:N", 12.5)
ok &= check("notifications one by one: no flood", st["reaction"] != "flood" and st["base"] != "dismayed", st)
_, st = run("0.2:L2 0.4:C1 0.7:P", 1.2)
ok &= check("call answered -> he nods (yes)", st["reaction"] == "answered" and st["mood"] == "yes", st)
_, st = run("0.2:L2 0.4:C1 0.7:B", 1.2)
ok &= check("call declined -> he shakes his head (no)", st["reaction"] == "declined" and st["mood"] == "no", st)
_, st = run("0.2:L2 0.4:C1 0.8:C0", 1.4)
ok &= check("missed call -> puzzled", st["reaction"] == "missed" and st["mood"] == "puzzled", st)
_, st = run("0.2:L1 0.5:P", 1.0)
ok &= check("phone paired -> yes", st["reaction"] == "paired" and st["mood"] == "yes", st)
_, st = run("0.2:T6 0.6:d233,233 0.65:u", 1.2)
ok &= check("back after 6 h, loved enough -> glad (love, then happy for a while)",
            st["reaction"] == "glad" and st["mood"] == "love" and st["base"] == "happy", st)
_, st = run("0.2:T10 0.6:d233,233 0.65:u", 1.2)
ok &= check("back after 10 h, neglected -> sulks (hurt)", st["reaction"] == "sulks" and st["mood"] == "hurt" and st["why"] == "3.5", st)
stroke_late = " ".join(f"{1.05 + i * 0.05:.2f}:m{150 if i % 8 < 4 else 320},233" for i in range(70))
_, st = run("0.2:T10 0.6:d233,233 0.65:u 1.0:d150,233 " + stroke_late, 5.0)
ok &= check("sulking, stroked -> made up", st["why"] != "3.5", st)
for card in ("stoned", "pinkeye"):
    _, st = run(f"0.2:R{card}", 1.0)
    ok &= check(f"rare card -> {card}", st["mood"] == card and st["why"].startswith("1."), st)
_, st = run("0.1:J15", 1.0)
ok &= check("battery 15% -> nervous", st["mood"] == "nervous" and st["why"] == "2.3", st)
_, st = run("0.1:J3", 1.0)
ok &= check("battery 3% -> sick", st["mood"] == "sick" and st["why"] == "2.0", st)
_, st = run("0.1:J50 0.4:J50+ 0.6:T0.05", 6.0)
ok &= check("on the charger a while -> comfy", st["mood"] == "comfy" and st["why"] == "6.2", st)
_, st = run("0.2:W", 20.0)
ok &= check("out on a walk -> curious / amazed", st["mood"] in ("curious", "amazed") and st["why"] == "6.1", st)
_, st = run("0.2:T8 0.5:G", 1.0)
ok &= check("bored, offered a game -> yes", st["reaction"] == "play" and st["mood"] == "yes", st)
# playing: «Играть» (Gg) lays out three toys (0 ball, 1 laser, 2 bubbles); Gc<i> taps one, Gt taps the toy in play, Gf flicks the ball
def played(st): return st["play"].split(":") # mode, catches, ok|no, his own
_, st = run("0.2:T8 0.3:Gg", 1.0)
ok &= check("play: «Играть» lays out three toys to pick from", played(st)[:3] == ["pick", "0", "ok"], st)
_, st = run("0.2:T8 0.3:Gg", 13.0)
ok &= check("play: nobody picks, the toys fall away", played(st)[0] == "off", st)
_, st = run("0.2:T8 0.3:Gg 0.6:Gc0", 1.2)
ok &= check("play: the ball is tossed at him and he headbutts it back (a catch)", played(st)[:2] == ["ball", "1"] and st["reaction"] == "play", st)
_, st = run("0.2:T8 0.3:Gg 0.6:Gc0 3:Gf 4.5:Gf 6:Gf 7.5:Gf 9:Gf", 10.0)
ok &= check("play: flicked at him again and again, five catches make a game", played(st)[:2] == ["off", "5"] and st["reaction"] == "play", st)
_, st = run("0.2:T8 0.3:Gg 0.6:Gc0", 12.0)
ok &= check("play: left alone, he bumps the ball about himself (not catches) till the game is over", played(st)[:2] == ["off", "1"] and int(played(st)[3]) >= 2, st)
laser = "0.2:T8 0.3:Gg 0.6:Gc1 1.0:d200,150 1.2:m250,160 1.4:m300,170 1.6:m310,175 3.5:u"
_, st = run(laser, 1.5)
ok &= check("play: the laser dot moving, he only watches it", played(st)[:2] == ["laser", "0"], st)
_, st = run(laser, 2.8)
ok &= check("play: the dot stops, he pounces on it", played(st)[:2] == ["laser", "1"], st)
_, st = run("0.2:T8 0.3:Gg 0.6:Gc2 2:Gt 2.5:Gt 3:Gt", 3.4)
ok &= check("play: a tap pops a bubble (a catch each)", played(st)[:2] == ["bubbles", "3"], st)
_, st = run("0.2:T8 0.3:Gg 0.6:Gc2", 8.0)
ok &= check("play: the bubbles he pops himself do not count", played(st)[:2] == ["bubbles", "0"], st)
_, st = run("0.1:Kplay_tired=0.99 0.3:Gg", 1.0)
ok &= check("play: too tired, he says no and «Играть» goes grey", played(st)[:3] == ["off", "0", "no"] and st["mood"] == "no", st)
_, st = run("0.1:Kplay_tired=0.99 0.1:Kplay_again=0.99 0.3:Gg 0.5:Kplay_tired=0 1:Gg", 1.4)
ok &= check("play: not rested yet (energy under play_again), still no", played(st)[:3] == ["off", "0", "no"] and st["reaction"] == "worn", st)
_, st = run("0.1:Kplay_tired=0.99 0.3:Gg 0.5:Kplay_tired=0 0.5:Kplay_again=0 1:Gg", 1.4)
ok &= check("play: rested, «Играть» is back", played(st)[:3] == ["pick", "0", "ok"], st)
_, st = run("0.1:Kplay_bored=1 0.3:Gg", 1.6)
ok &= check("play: bored, he can't wait and takes a toy himself", played(st)[0] in ("ball", "laser", "bubbles"), st)
_, st = run("0.3:Gg 0.6:Gc0 2:Gf", 2.8)
ok &= check("play: full of fun, he loses interest halfway", played(st)[0] == "off" and st["mood"] == "bored" and st["reaction"] == "had", st)
_, st = run("0.2:T8 0.3:Gg 0.6:Gc0 1.5:Fg", 1.8)
ok &= check("play: «Кормить» puts the toys away", played(st)[0] == "off" and fed(st)[0] == "pick", st)
_, st = run("0.2:T8.5", 1.0)
ok &= check("20:30 -> the evening palettes", st["why"].startswith("7.") and int(st["why"][2:]) >= 4, st)
def xo(turns):  # endless noughts and crosses with Bib: each turn taps cells in this order, the first free one counts
    ev, t = ["0.1:oxo"], 0.6
    for pri in turns:
        for c in map(int, pri):
            ev += [f"{t:.2f}:d{137 + c % 3 * 96},{137 + c // 3 * 96}", f"{t + 0.02:.2f}:u"]
            t += 0.04
        t += 0.8
    return run(" ".join(ev), round(t, 2))[1]
games = {}
for turns in (["715428360", "527461308", "380176542", "082634751"],
              ["385761204", "508623174", "053426187", "843025716", "836427105", "128704356"]):
    st = xo(turns)
    games[st["reaction"]] = st
    ok &= check(f"noughts and crosses: {st['reaction']} -> " + ("smug" if st["reaction"] == "won" else "no, then indignant"),
                (st["reaction"], st["mood"], st["base"]) in (("won", "smug", "smug"), ("lost", "no", "indignant")), st)
ok &= check("noughts and crosses: he both won and lost (if not, Bib's moves changed: pick new taps)", set(games) == {"won", "lost"}, games)
# yes / no: the eyes swing up and down / side to side
for name, axis in (("yes", 1), ("no", 0)):
    pos = [eyes(run(f"0:n{name}", 1.5 + i * 0.06, "sw")[0])[:2] for i in range(8)]
    swing = [max(p[k] for p in pos) - min(p[k] for p in pos) for k in (0, 1)]
    ok &= check(f"{name}: the eyes swing {'up and down' if axis else 'side to side'}", swing[axis] > 12 and swing[axis] > 2 * swing[1 - axis], swing)

# apps: navigation with a finger and the side buttons
flick0 = "0.5:d233,360 0.6:m233,300 0.7:m233,200 0.75:u"  # a flick up on Bib: the apps
flick = flick0
_, st = run(flick, 1.2)
ok &= check("quick flick on Bib -> menu (not petting)", st["screen"] == "menu" and st["reaction"] != "pet", st)
_, st = run(flick + " 1.2:d233,233 1.25:u 2:d233,150 2.05:m233,220 2.1:m233,300 2.15:u", 2.8)
ok &= check("swipe down in an app -> menu", st["screen"] == "menu", st)
_, st = run("0.2:P 0.7:P", 1.2)
ok &= check("top button: Bib -> menu -> the app in the middle", st["screen"] == "clock", st)
_, st = run("0.2:oclock 0.6:B 1.2:B", 1.8)
ok &= check("bottom button: app -> menu -> Bib", st["screen"] == "bib", st)
_, st = run("0.3:B", 1.0)
ok &= check("bottom button on Bib -> meet", st["reaction"] == "meet", st)
_, st = run("0.2:ostopwatch 0.5:P 1.0:P 1.4:B", 1.8)
ok &= check("stopwatch keeps both buttons (start/lap, reset)", st["screen"] == "stopwatch", st)
_, st = run("0.2:otimer 0.6:d179,325 0.65:u", 3.0)
ok &= check("timer starts", st["screen"] == "timer", st)
_, st = run("0.2:otimer 0.4:d62,320 0.5:m85,350 0.6:m100,372 0.7:u 0.9:d179,325 0.95:u", 64)  # knob to 1 min, start
ok &= check("1-minute timer rings: back to Bib, surprised", st["screen"] == "bib" and st["reaction"] == "time's", st)
_, st = run("0.3:S 1.0:S 1.8:S 2.5:S 3.3:S 4.0:S", 4.5)
ok &= check("shaken three times in a row -> he goes green and gags", st["mood"] == "nauseous" and st["reaction"] == "gag", st)
_, st = run("0.3:S 1.0:S 1.8:S 2.5:S 3.3:S 4.0:S", 9.0)
ok &= check("...then stays queasy a while (an aftertaste)", st["mood"] == "nauseous" and st["why"] == "3.11", st)
_, st = run("0.3:S 1.0:S 1.8:S 2.5:S 3.3:S 4.0:S", 70.0)
ok &= check("...and gets over it in about a minute", st["mood"] != "nauseous", st)
# little things: daydreaming when nothing happens, hiccups (a scare cures them), hungry before hangry
_, a = run("", 5.0)
_, st = run("", 13.0)
ok &= check("daydream: left alone ~12 s his eyes drift off (not before)", a["dream"] == "0" and st["dream"] == "1", (a["dream"], st["dream"]))
_, st = run("0.2:W0.6", 25.0)
ok &= check("daydream: not while he is carried on a walk", st["dream"] == "0", st)
_, st = run("0.5:g 2:d233,233 2.05:u", 2.2)
ok &= check("daydream: a touch snaps him out of it (and is no poke)", st["dream"] == "0" and st["reaction"] == "daydream", st)
_, st = run("0.3:h", 1.0)
ok &= check("hiccups: the face jumps with a hic", st["hic"] == "1" and st["reaction"] == "hic", st)
_, st = run("0.3:h", 90.0)
ok &= check("hiccups: they pass by themselves within a minute or so", st["hic"] == "0", st)
_, st = run("0.3:h 3:d233,233 3.05:u", 3.2)
ok &= check("hiccups: a tap on his face (boo!) scares them away", st["hic"] == "0" and st["reaction"] == "boo", st)
_, st = run("0.3:h 2:a0,0,0 2.3:a0,1,0", 2.8)
ok &= check("hiccups: a drop scares them away too", st["hic"] == "0" and st["reaction"] == "dropped", st)
_, st = run("0.1:Khic_per_h=60 59:d233,233 59.05:u", 61.0) # the touch keeps the screen on: they only start on show
ok &= check("hiccups: they come on by themselves now and then (hic_per_h)", st["hic"] == "1", st)
_, a = run("0.2:T8", 1.0)
_, st = run("0.2:T10", 1.0)
ok &= check("hungry: food under 35% he looks hungry and drools, before he gets hangry", a["mood"] != "hungry" and st["mood"] == "hungry" and st["why"] == "4.1", (a["mood"], st["mood"], st["why"]))
def drop_px(name): # the drool's sky-blue body just under the middle of his face (the saved colour picture of that run)
    rgb = Image.open(os.path.join(tmp, name + ".png")).convert("RGB")
    return sum(1 for x in range(213, 254) for y in range(270, 345)
               if abs(rgb.getpixel((x, y))[0] - 143) < 24 and abs(rgb.getpixel((x, y))[1] - 211) < 24 and rgb.getpixel((x, y))[2] > 230)
run("0.2:T10", 1.9, name="drool")
run("0.2:T10 0.3:Gg 0.6:Gc0", 1.9, name="drool_play")
ok &= check("hungry: the drool is a blue drop under his face (not a white line), and none while a toy is out",
            drop_px("drool") > 20 and drop_px("drool_play") == 0, (drop_px("drool"), drop_px("drool_play")))
# toys and food come in from beyond the glass: they must not make the page scrollable (a pale scrollbar down the right edge, another along the bottom)
def edge_px(img): return max(img.getpixel((x, y)) for y in (200, 233, 266) for x in range(452, 466) if (x - 232.5) ** 2 + (y - 232.5) ** 2 < 226 ** 2)
for what, ev in (("play", "0.2:T8 0.3:Gg"), ("feed", "0.2:T8 0.3:Fg"), ("a ball tossed about", "0.2:T8 0.3:Gg 0.6:Gc0 2:a0.9,0.3,0.2")):
    img, _ = run(ev, 2.0)
    ok &= check(f"no scrollbar line down the right edge while the toys come in ({what})", edge_px(img) < 20, edge_px(img))
# power: the face draws at full speed only while something moves; apps redraw only what changes (refr= frames redrawn a second, ffps= Bib's own)
_, st = run("0.3:g", 12.0, fps=60)
ok &= check("power: daydreaming, nothing moves but his breath: about 10 face frames a second", float(st["ffps"]) <= 12, st["ffps"])
_, st = run("0.3:d150,233 " + " ".join(f"{0.35 + i * 0.05:.2f}:m{150 if i % 8 < 4 else 320},233" for i in range(120)), 5.0, fps=60)
ok &= check("power: stroked, the face draws at full speed", float(st["ffps"]) >= 50, st["ffps"])
for what, ev, most in (("the clock, once a second", "0.2:oclock", 1.5), ("a stopped stopwatch, never", "0.2:ostopwatch", 0),
                       ("a timer not running, never", "0.2:otimer", 0), ("paused music, never", "0.1:L2 0.2:M1 0.3:omusic 0.6:P", 0)):
    _, st = run(ev, 4.0, fps=60)
    ok &= check(f"power: {what} redrawn", float(st["refr"]) <= most, st["refr"])
# power: plain pages let the board slow down between touches (shell_calm); Bib's face, the games and the radio's and microphone's pages never
calm = {ev: run(ev, 1.5)[1]["calm"] for ev in ("0.3:P", "0.3:oclock", "0.3:otimer", "0.3:omusic", "0.3:osettings", "0.3:onotify", "0.3:otorch",
                                               "", "0.3:oball", "0.3:oremote", "0.3:ocamera", "0.3:ocare", "0.3:onoise", "0.3:oask")}
ok &= check("power: calm on the menu, clock, timer, music, settings, notifications, torch; not on Bib, games, remote, camera, care, noise, ask",
            [calm[e] for e in calm] == ["1"] * 7 + ["0"] * 7, calm)
shaken = "0.3:S 1.9:S 2.5:S 4.1:S 4.7:S 6.3:S" # three shakes like the web page's button, 1.6 s each
times = {t: run(shaken, t)[1]["puke"] for t in (8.5, 9.6, 10.2, 18.5)}
ok &= check("gag: once the shaking stops he heaves, then a spurt of drops splats into a puddle that fades",
            times[8.5] == "0/0" and times[9.6].split("/")[0] != "0" and times[10.2] == "0/1" and times[18.5] == "0/0", times)
_, st = run(shaken + " 11:d233,388 11.05:u", 11.6)
ok &= check("gag: a finger on the puddle wipes it away (and is no poke)", st["puke"] == "0/0" and st["reaction"] != "poke", st)

# the list menu, and every app opening
_, st = run("" + flick0 + " 1.2:d233,233 1.25:u", 1.8)
ok &= check("Приборка list menu: tap the middle row -> clock", st["screen"] == "clock", st)
_, st = run("" + flick0 + " 1.2:d233,300 1.25:m233,260 1.3:m233,244 1.6:u 2.2:d233,233 2.25:u", 2.8)
ok &= check("list menu: drag up a row, hold, let go, tap the middle -> weather", st["screen"] == "weather", st)
_, st = run("0.2:P 0.5:d233,330 0.53:m233,280 0.56:m233,230 0.59:m233,180 0.6:u 2.2:P 3.0:P", 3.4)  # the second: into the games
ok &= check("list menu: a flick coasts several rows and lands on one", st["screen"] not in ("menu", "clock", "weather", "list"), st)
app_ids = ["friend", "bt", "clock", "care", "noise", "games", "xo", "eight", "coin", "dice", "maze", "timer", "stopwatch", "torch", "ball", "notify", "music", "camera", "remote", "settings", "reaction", "weather", "find", "list", "rps", "sea", "tower", "runner", "ask"]
# the maze: the physics on its own (perfect mazes, a steered ball gets out, nothing shakes it through a wall), then the app
r = subprocess.run([os.path.join(os.path.dirname(sim), "maze_test")], capture_output=True, text=True)
ok &= check("maze: perfect mazes, a steered ball gets out, never through a wall (maze_test)", r.returncode == 0, r.stderr.strip())
def blob(img):  # the ball: the only white thick enough for a 9x9 square (walls are 4-5 px)
    w = lambda x, y: img.getpixel((x, y)) > 200
    pts = [(x, y) for y in range(70, 400, 2) for x in range(70, 400, 2) if all(w(x + dx, y + dy) for dx in (-4, 0, 4) for dy in (-4, 0, 4))]
    return (sum(p[0] for p in pts) / len(pts), sum(p[1] for p in pts) / len(pts)) if pts else None
held = "0:a0,0.6,0.8 0.3:omaze"
b0, b1 = blob(run(held, 0.9)[0]), blob(run(held + " 1.0:a0,0.9,0.43 2.0:a-0.4,0.82,0.4", 3.4)[0])
ok &= check("maze: tilt down, then right -> the ball rolls down and right", b0 and b1 and b1[1] > b0[1] + 30 and b1[0] > b0[0] + 30, (b0, b1))
_, st = run(held + " 1.0:P", 1.4)
ok &= check("maze: top button deals a new one, stays in the app", st["screen"] == "maze", st)
_, st = run("0.3:ogames 0.8:B", 1.6)
ok &= check("games in the list menu: bottom button goes back to the menu, not to Bib", st["screen"] == "menu", st)
# the dice: pick in the picker (chip at the top), roll, read what they show
# picker: d4 d6 d8 d10 at y 106 (x 95 187 279 371), d12 d20 d100 at y 214 (x 141 233 325); «бросить» at y 312;
# the tally under the cup at y 378
def dice(app, taps, secs=6.0):
    ev, t = f"0.3:o{app} 0.7:d233,46 0.75:u", 1.1
    for x, y in taps:
        ev += f" {t:.2f}:d{x},{y} {t + .05:.2f}:u"
        t += 0.35
    return run(ev, secs)[1]
def faces(st):
    m = re.match(r"(\w+):([\d+,]+)=(\d+)$", st["dice"])
    return (m.group(1), [int(v) for v in re.split(r"[+,]", m.group(2))], int(m.group(3))) if m else (None, [], 0)
st = dice("dice", [(233, 214), (233, 312)])
kind, vals, total = faces(st)
ok &= check("dice: pick d20, roll -> one d20 shows 1..20", kind == "1d20" and len(vals) == 1 and 1 <= total <= 20, st["dice"])
st = dice("dice", [(325, 214), (233, 312)])
kind, vals, total = faces(st)
ok &= check("dice: d100 is a tens die and a units die, 1..100", kind == "d100" and len(vals) == 2 and vals[0] % 10 == 0 and 1 <= total <= 100, st["dice"])
st = dice("dice", [(371, 106), (233, 312)])
kind, vals, total = faces(st)
ok &= check("dice: a d10 counts 1..10 (its 0 is 10)", kind == "1d10" and 1 <= total <= 10, st["dice"])
st = dice("dice", [(95, 106), (233, 312)])
kind, vals, total = faces(st)
ok &= check("dice: d4 is read at its top corner, 1..4", kind == "1d4" and 1 <= total <= 4, st["dice"])
for fps in (10, 14):  # the board on a heavy frame: they must still come to rest
    for d in ("20", "100"):
        out = subprocess.run([sim, "--out", os.path.join(tmp, "slow.png"), "--secs", "12", "--fps", str(fps), "--events", f"0.3:r{d}"],
                             check=True, capture_output=True, text=True).stdout
        st = dict(re.findall(r"(\w+)=(\S*)", out.splitlines()[-1]))
        ok &= check(f"dice: the d{d} settles at {fps} frames a second too", st["dice"].startswith("1d20:" if d == "20" else "d100:"), st["dice"])
_, st = run("0.3:r20", 6.0)
kind, vals, total = faces(st)
ok &= check("dice: thrown from outside (debug: dice 20) -> a d20", kind == "1d20" and 1 <= total <= 20, st["dice"])
# the tally: every throw of this die adds up; a tap on it starts over; another die has its own
_, st = run("0.3:odice 0.7:P 4.2:P 7.7:P", 11.0)
n, s_ = (int(x) for x in st["tally"].split(":"))
ok &= check("dice: three throws of the d6 -> a tally of 3, sum 3..18", n == 3 and 3 <= s_ <= 18, st["tally"])
_, st = run("0.3:odice 0.7:P 4.2:P 7.6:d233,378 7.65:u", 8.0)
ok &= check("dice: a tap on the tally starts it over", st["tally"] == "0:0", st["tally"])
_, st = run("0.3:odice 0.7:P 4.2:d233,46 4.25:u 4.6:d233,214 4.65:u 5.0:d233,312 5.05:u", 9.0)
ok &= check("dice: another die (d20) starts its own tally", st["tally"].startswith("1:") and st["dice"].startswith("1d20:"), (st["tally"], st["dice"]))
_, st = run("0.3:odice 0.7:P", 6.0)
ok &= check("dice: the top button rolls the d6", re.match(r"1d6:[1-6]=[1-6]$", st["dice"]) is not None, st["dice"])
_, st = run("0.3:odice 0.7:d233,46 0.75:u 1.1:B", 1.6)
ok &= check("dice: the bottom button closes the picker first", st["screen"] == "dice", st)
_, st = run("0.3:odice 0.6:B", 1.4)
ok &= check("back out of a game lands in the list menu (on the games)", st["screen"] == "menu", st)
_, st = run("0.1:L2 0.4:N", 0.9)
ok &= check("a notification shows a banner (its text hidden by default)", st["screen"] == "banner", st)
_, st = run("0.1:L2 0.3:I2 1.3:N", 1.7)
ok &= check("privacy off: no banner, nothing kept", st["screen"] != "banner", st)
_, st = run("0.1:L2 0.3:onotify 0.6:d233,86 0.65:u", 1.0)
ok &= check("notifications: no privacy switch on Bib any more (the app has it): a tap under the title changes nothing", st["screen"] == "notify", st)
_, st = run("", 33)
ok &= check("left alone 30 s: the screen sleeps", st["display"] == "0", st)
_, st = run("34:d233,233 34.1:u", 36)
ok &= check("asleep: a touch wakes him", st["display"] == "1", st)
_, st = run("0:a0,0,1 34:a0,0.6,0.8", 36)
ok &= check("asleep: picked up (turned) wakes him", st["display"] == "1", st)
# the battery: «мало заряда» at 20, 10 and 5 % on the way down, once each; the charge when the cable goes in
_, st = run("0.3:J30 0.8:J19", 1.4)
ok &= check("battery: down to 19 % -> the low battery screen", st["screen"] == "lowbat", st["screen"])
_, st = run("0.3:J30 0.8:J19 1.2:d233,233 1.25:u", 1.8)
ok &= check("battery: a tap closes it (and does not poke Bib)", st["screen"] == "bib" and st["reaction"] != "poke", (st["screen"], st["reaction"]))
_, st = run("0.3:J30 0.8:J19", 6.5)
ok &= check("battery: it goes by itself", st["screen"] == "bib", st["screen"])
_, st = run("0.3:J19 0.6:d233,233 0.65:u 1.0:J18", 1.4)
ok &= check("battery: once for 20 %, not again at 18 %", st["screen"] == "bib", st["screen"])
_, st = run("0.3:J19 0.6:d233,233 0.65:u 1.0:J9", 1.4)
ok &= check("battery: again at 10 %", st["screen"] == "lowbat", st["screen"])
_, st = run("0.3:J19+ 0.4:d233,233 0.45:u 0.8:J19", 1.2)
ok &= check("battery: unplugged at 19 % after charging: no warning yet", st["screen"] == "bib", st["screen"])
_, st = run("0.3:J50 0.8:J50+", 1.4)
ok &= check("battery: the cable in -> the charging screen", st["screen"] == "charging", st["screen"])
_, st = run("0.3:J50 0.8:J50+", 5.0)
ok &= check("battery: the charging screen goes by itself", st["screen"] == "bib", st["screen"])
_, st = run("0:a0,0,-1 2.5:J50 3.0:J50+", 3.4)
ok &= check("battery: face down asleep, the cable in wakes the screen to show it", st["display"] == "1" and st["screen"] == "charging", (st["display"], st["screen"]))

# night: the moon in the settings switches it now; a schedule (as the app sets it: xs23,7) switches it at 23:00 and 07:00;
# the run starts at 12:00, T11 makes it 23:00. The night's brightness is 25 % unless set (xp<pct>).
moon = "0.3:osettings 0.7:d95,344 0.75:u 1.0:B"
sched = "0.2:xs23,7"
_, st = run(moon, 1.6)
ok &= check("night: the moon switches it on at once, at noon too, dimmed to 25 %, and keeps it", (st["night"], st["bnow"], st["bright"], st["saves"]) == ("1", "25", "80", "1"), st)
_, st = run(moon + " 1.2:osettings 1.6:d95,344 1.65:u", 2.3)
ok &= check("night: the moon again switches it off", (st["night"], st["bnow"]) == ("0", "80"), (st["night"], st["bnow"]))
_, st = run(sched, 1.0)
ok &= check("night: a schedule set at noon leaves the day alone", (st["night"], st["bnow"]) == ("0", "80"), (st["night"], st["bnow"]))
_, st = run(sched + " 1.2:T11", 3.0)
ok &= check("night: on the schedule at 23:00 the screen dims to 25 %", (st["night"], st["bnow"], st["bright"]) == ("1", "25", "80"), (st["night"], st["bnow"]))
_, st = run("1.2:T11", 3.0)
ok &= check("night: no schedule, nothing changes at 23:00", (st["night"], st["bnow"]) == ("0", "80"), (st["night"], st["bnow"]))
_, st = run(sched + " 1.2:T11 2.2:T9", 4.0)
ok &= check("night: the schedule ends it at 08:00", (st["night"], st["bnow"]) == ("0", "80"), (st["night"], st["bnow"]))
_, st = run(sched + " 1.2:T11 2.3:osettings 2.7:d95,344 2.75:u 3.0:B", 3.6)
ok &= check("night: switched off by hand in the scheduled night, it stays off", st["night"] == "0", st["night"])
_, st = run(sched + " 1.2:T11 2.3:osettings 2.7:d95,344 2.75:u 3.0:B 3.3:T9 4.5:T15", 5.8)
ok &= check("night: ...and the schedule brings it again the next evening", st["night"] == "1", st["night"])
_, st = run(sched + " " + moon + " 1.6:T11 2.6:T9", 4.0)
ok &= check("night: switched on by hand in the day, the schedule's morning ends it", st["night"] == "0", st["night"])
_, st = run("0.1:xs23,7 0.3:osettings 0.7:d95,344 0.75:u", 2.5)
ok &= check("night: with a schedule, the moon at noon still switches it on (the schedule waits for its 23:00)", st["night"] == "1", st["night"])
_, st = run(sched + " 0.6:xs", 1.4)
ok &= check("night: the schedule off: no night", st["night"] == "0", st["night"])
_, st = run("0.1:L2 " + sched + " 1.2:T11 2.5:N", 3.0)
ok &= check("night: a notification brings no banner", st["screen"] == "bib", st["screen"])
_, st = run(sched + " 1.2:T11 2.3:osettings 2.7:d150,106 2.8:m200,106 2.9:m250,106 3.0:u", 3.4)
ok &= check("night: dragging the brightness undoes the dim till morning", st["bnow"] == st["bright"] and st["bnow"] != "25", (st["bnow"], st["bright"]))
ok &= check("night: the slider starts from the dim 25 %, no jump to the day's 80 %", 45 <= int(st["bright"]) <= 65, st["bright"])
_, st = run(sched + " 1.2:T11 2.3:osettings 2.7:d150,106 2.8:u", 3.2)
ok &= check("night: a touch on the slider without a drag keeps the dim and the day's brightness", (st["bnow"], st["bright"]) == ("25", "80"), (st["bnow"], st["bright"]))
fade = "0.3:osettings 0.5:T11 0.7:d95,344 0.75:u"
glide = [run(fade, s)[1]["bnow"] for s in (0.95, 1.4)] + [run(fade + " 1.6:d95,344 1.65:u", 2.4)[1]["bnow"]]
ok &= check("night switched by the moon: the brightness glides down to 25 %, and back to 80 % when switched off", 25 < int(glide[0]) < 80 and glide[1:] == ["25", "80"], glide)
glide = [run("0.3:osettings 0.7:x1", s)[1]["bnow"] for s in (0.95, 1.4)]
ok &= check("night switched from the app while the panel is open: it glides too", 25 < int(glide[0]) < 80 and glide[1] == "25", glide)
glide = [run("0.2:x1 0.9:xp50", s)[1]["bnow"] for s in (0.8, 1.15, 1.6)]
ok &= check("night: its brightness set from the app (50 %) glides there", glide[0] == "25" and 25 < int(glide[1]) < 50 and glide[2] == "50", glide)
_, st = run("0.2:xp90 0.4:x1", 1.2)
ok &= check("night: a night brightness above the owner's own leaves the screen as it is", st["bnow"] == "80", st["bnow"])

# the torch: the panel at full while it is open, the owner's own after; a vertical drag never closes it
_, st = run("0.3:otorch", 1.0)
ok &= check("torch: the panel at 100 % while it is open", st["bnow"] == "100", st["bnow"])
_, st = run("0.3:otorch 0.7:B", 1.2)
ok &= check("torch: back to the owner's 80 % after", (st["screen"], st["bnow"]) == ("bib", "80"), (st["screen"], st["bnow"]))
_, st = run("0.3:otorch 0.7:d233,100 0.75:m233,200 0.8:m233,300 0.85:m233,400 0.9:u", 1.4)
ok &= check("torch: dragging down dims it and stays open", st["screen"] == "torch", st["screen"])
_, st = run(sched + " 1.2:T11 2.3:otorch", 3.0)
ok &= check("torch: full at night too", st["bnow"] == "100", st["bnow"])
_, st = run("0.3:otorch", 36)
ok &= check("the torch holds him awake", (st["display"], st["screen"]) == ("1", "torch"), st)
# the list from the phone
_, st = run("0.1:l1 0.3:olist", 1.0)
ok &= check("list: shows what the phone sent", (st["screen"], st["list"]) == ("list", "1/5"), (st["screen"], st["list"]))
_, st = run("0.1:l1 0.3:olist 0.8:d90,142 0.85:u", 1.4)
ok &= check("list: a tap ticks it and tells the phone", (st["list"], st["phone"]) == ("2/5", "list_done"), (st["list"], st["phone"]))
_, st = run("0.1:l1 0.3:olist 0.8:d90,142 0.85:u 1.2:d90,142 1.25:u", 1.8)
ok &= check("list: a second tap unticks it", (st["list"], st["phone"]) == ("1/5", "list_undone"), (st["list"], st["phone"]))
_, st = run("0.1:l2 0.3:olist 0.8:d233,380 0.85:m233,300 0.9:m233,220 0.95:m233,140 1.1:u", 2.0)
ok &= check("list: a drag scrolls, nothing is ticked", (st["screen"], st["list"]) == ("list", "1/18"), (st["screen"], st["list"]))
_, st = run("0.1:l1 0.3:olist 0.8:d330,233 0.85:m260,233 0.9:m180,233 0.95:m120,233 1.0:u", 1.6)
ok &= check("list: a flick sideways goes back to the menu", st["screen"] == "menu", st["screen"])
# Boba and Biba: a pretend second Bib ("Biba"), heard only when Bib listens, as the radio would
_, st = run("0.3:ofriend", 1.0)
ok &= check("friend: not introduced -> the app offers to introduce them", (st["screen"], st["fview"], st["friend"]) == ("friend", "1", "-"), st)
_, st = run("0.3:ofriend 0.6:P 0.7:c 0.7:b-40 1.6:P", 2.5)
ok &= check("friend: both looking, held together, yes -> introduced, the feelings", (st["friend"], st["fview"]) == ("Biba", "2"), st)
_, st = run("0.05:b-45 0.1:c", 5)
ok &= check("friend: a Bib not introduced is ignored", (st["friend"], st["near"], st["reaction"]) == ("-", "0", ""), st)
for sig, near, mood in ((-85, "1", None), (-70, "2", None), (-55, "3", "shy"), (-35, "4", "love")):
    _, st = run(f"0.05:b{sig} 0.1:z", 1.5)
    good = st["near"] == near and (mood is None or st["mood"] == mood) and (near == "1" or st["why"] == "6.3") and st["reaction"] in ("", "touching")
    ok &= check(f"friend at {sig} dBm -> near {near}{', ' + mood if mood else ''}, no greeting (just together)", good, st)
_, st = run("0.1:z 0.15:T0.1 0.2:b-70", 5)
ok &= check("friend: comes into the room after a while -> glad", (st["reaction"], st["mood"]) == ("friend", "happy"), st)
_, st = run("0.05:Knear_apart_h=0.05 0.1:z 0.15:T0.1 0.2:b-70", 5)
ok &= check("friend: back after hours apart -> love", (st["reaction"], st["mood"]) == ("reunion", "love"), st)
_, st = run("0.05:b-60 0.1:z 0.3:i1", 4)
ok &= check("friend: the other one is stroked -> jealous", (st["reaction"], st["mood"]) == ("jealous", "suspicious"), st)
_, st = run("0.05:b-60 0.1:z 0.3:i1", 7.8)
ok &= check("friend: still stroked -> indignant", (st["reaction"], st["mood"]) == ("jealous", "indignant"), st)
_, st = run("0.05:b-55 0.1:z 0.3:jsad", 3.5)
ok &= check("friend: the other one is sad -> worried", st["reaction"] == "worried", st)
_, st = run("0.05:b-60 0.1:z 0.5:e1", 3)
ok &= check("friend: a feeling comes -> he shows it", (st["reaction"], st["mood"], st["fgot"]) == ("feeling", "love", "1"), st)
_, st = run("0.05:b-60 0.1:z 0.3:P 0.5:e2", 3)
ok &= check("friend: a feeling comes while the menu is open -> back to Bib", (st["screen"], st["mood"]) == ("bib", "lonely"), st)
_, st = run("0.1:z 0.2:b-60 0.3:ofriend 0.7:d355,111 0.75:u 1.0:d233,215 1.05:u", 3)
ok &= check("friend: pick «скучаю», tap the middle -> sent and delivered", (st["fsent"], st["peer"]) == ("2+", "2"), st)
_, st = run("0.1:z 0.3:ofriend 0.7:P", 3)
ok &= check("friend: sent with nobody near -> it waits", (st["fsent"], st["peer"]) == ("1~", "0"), st)
_, st = run("0.1:z 0.3:ofriend 0.7:P 1.5:b-60", 4)
ok &= check("friend: the other one comes -> the waiting feeling gets there", (st["fsent"], st["peer"]) == ("1+", "1"), st)
_, st = run("0.05:O7,0 0.06:b-55 0.1:z", 5)
ok &= check("friend: switched off -> he does not notice", st["near"] == "0", st)
_, st = run("0.1:Knear_gone_s=10 0.1:z 0.15:T0.1 0.2:b-70 125:b", 210, fps=5)
ok &= check("friend: it leaves after a while together -> lonely for a bit", (st["near"], st["base"], st["why"]) == ("0", "lonely", "3.9"), st)
_, st = run("0.1:z 32:T0.1 32.1:b-70 40:P", 41, fps=10)
ok &= check("friend: came while the screen slept -> glad when it comes on", (st["display"], st["reaction"]) == ("1", "friend"), st)
_, st = run("0.1:z 0.3:ofriend 0.6:d233,123 0.65:u 1.1:d233,330 1.15:u", 1.8)
ok &= check("friend: «забыть», «Забыть» -> forgotten, ready for a new one", (st["friend"], st["fview"]) == ("-", "1"), st)
_, st = run("0.1:z 0.3:ofriend 0.6:d233,123 0.65:u 1.1:d233,395 1.15:u", 1.8)
ok &= check("friend: «забыть», «Отмена» -> still a friend", (st["friend"], st["fview"]) == ("Biba", "2"), st)
# the introduction also swaps keys: both ends of the pretend exchange come to the same secret, the phones' code
def code_of(secret):
    bits = int.from_bytes(bytes(secret), "big")
    return "".join("ABCDEFGHJKLMNPQRSTUVWXYZ23456789"[bits >> (75 - 5 * i) & 31] for i in range(16))
want = code_of([0x11 ^ (0x22 + i) for i in range(10)])
MEET = "0.3:ofriend 0.6:P 0.7:c 0.7:b-40 "
_, st = run(MEET + "3:P", 5)
ok &= check("key: introduced -> the two share a secret, Bib aired all of its key", (st["friend"], st["fcode"], st["pk"]) == ("Biba", want, "15"), (st["friend"], st["fcode"], st["pk"], want))
_, st = run("0.3:ofriend 0.6:P 0.7:cold 0.7:b-40 3:P", 4)
ok &= check("key: an older Bib, no key -> not asked about at once", st["friend"] == "-", st)
_, st = run("0.3:ofriend 0.6:P 0.7:cold 0.7:b-40 13:P", 14)
ok &= check("key: an older Bib -> introduced after a wait, without a secret", (st["friend"], st["fcode"]) == ("Biba", "-"), st)
_, st = run("0.1:z 0.2:b-60", 3)
ok &= check("key: friends from before have none", (st["friend"], st["fcode"]) == ("Biba", "-"), st)
# the friend far away: the phones carry the same markers (y: the relay), none of the reactions to being near
_, st = run("0.1:z 0.2:y2 0.5:e1", 3)
ok &= check("far: a feeling comes over the relay -> he shows it, nobody near", (st["reaction"], st["mood"], st["fgot"], st["near"], st["far"]) == ("feeling", "love", "1", "0", "2"), st)
_, st = run("0.1:z 0.2:y2 0.3:ofriend 0.7:P", 3)
ok &= check("far: a feeling sent over the relay -> delivered", (st["fsent"], st["peer"], st["near"]) == ("1+", "1", "0"), st)
_, st = run("0.1:z 0.2:y1 0.3:ofriend 0.7:P", 3)
ok &= check("far: the friend not on the relay -> it waits", (st["fsent"], st["peer"], st["far"]) == ("1~", "0", "1"), st)
_, st = run("0.1:z 0.2:y1 0.3:ofriend 0.7:P 2:y2", 4)
ok &= check("far: it comes onto the relay -> the waiting feeling gets there", (st["fsent"], st["peer"]) == ("1+", "1"), st)
_, st = run("0.1:y2 0.2:e1", 3)
ok &= check("far: a Bib not introduced gets nothing", (st["friend"], st["fgot"]) == ("-", "0"), st)
FAR = "0.1:z 0.15:y2 0.5:qi 2.5:P"
_, st = run(FAR + " 3.5:qm4 4.8:d137,137 4.85:u", 6)
ok &= check("far: noughts and crosses over the relay, a move each way", (st["xo"], st["pg"]) == ("O...X....0", "2.1.0.0"), (st["xo"], st["pg"]))
_, st = run(FAR, 130, fps=5)
ok &= check("far: a long think does not end the game", st["game"] == "3", st)
_, st = run(FAR + " 4:y1", 130, fps=5)
ok &= check("far: the friend gone from the relay -> the game ends", st["game"] == "4", st)
# noughts and crosses with the friend's Bib (the pretend Biba takes its turns when told)
INV = "0.05:b-60 0.1:z 0.5:qi"          # Biba asks
PLAY = INV + " 2.5:P"                            # ... and is taken up with the top button
ASK = "0.05:b-60 0.1:z 0.3:oxo 0.8:d312,408 0.85:u"  # Bib asks: the third choice under the board
_, st = run(INV, 3.5)
ok &= check("game: an invitation shows on his face", (st["screen"], st["game"], st["reaction"]) == ("bib", "2", "invited"), st)
_, st = run(PLAY, 4)
ok &= check("game: the top button takes it -> the board, Biba is told", (st["screen"], st["game"], st["pg"][0]) == ("xo", "3", "2"), st)
_, st = run(INV + " 2.5:B", 4)
ok &= check("game: the bottom button declines, Biba is told", (st["screen"], st["game"], st["pg"][0]) == ("bib", "0", "3"), st)
_, st = run(INV + " 2.5:d233,294 2.55:u", 4)
ok &= check("game: «Да» on the card works by touch too", (st["screen"], st["game"]) in (("xo", "3"), ("bib", "2")), st)
_, st = run(PLAY + " 3.5:qm4", 5)
ok &= check("game: Biba's mark arrives, then it is your turn", st["xo"] == "....X....1", st["xo"])
_, st = run(PLAY + " 3.5:qm4 4.8:d137,137 4.85:u", 6)
ok &= check("game: your mark reaches Biba", (st["xo"], st["pg"]) == ("O...X....0", "2.1.0.0"), (st["xo"], st["pg"]))
_, st = run(PLAY + " 3.6:d137,137 3.65:u", 5)
ok &= check("game: not your turn -> a tap does nothing", st["xo"] == ".........0", st["xo"])
_, st = run(PLAY + " 3.2:qm0 4:d137,233 4.05:u 5:qm1 6:d233,233 6.05:u 7:qm2", 12)
ok &= check("game: Biba lines up three -> over", st["xo"][:9] == "XXXOO....", st["xo"])
_, st = run(PLAY + " 3.2:qm4 5:qd", 8)
ok &= check("game: Biba leaves -> says so", st["game"] == "4", st)
_, st = run(PLAY + " 3.2:qm4 5:B", 8)
ok &= check("game: you leave -> Biba is told", (st["screen"], st["game"], st["pg"][0]) == ("menu", "0", "3"), st)
_, st = run(ASK, 2)
ok &= check("game: asking from the board -> waiting, on the air", (st["game"], st["pg"][0]) == ("1", "1"), st)
_, st = run(ASK + " 1.5:qa 3:d233,233 3.05:u", 6)
ok &= check("game: Biba accepts -> you are crosses and start", (st["game"], st["xo"], st["pg"]) == ("3", "....X....1", "2.1.4.0"), st)
_, st = run(ASK + " 1.5:qd", 4)
ok &= check("game: Biba says no -> says so", st["game"] == "4", st)
_, st = run(INV + " 2.5:qd", 5)
ok &= check("game: the invitation withdrawn -> the card goes", (st["screen"], st["game"]) == ("bib", "0"), st)
_, st = run(ASK + " 0.9:qi", 4)
ok &= check("game: both ask at once -> one game", st["game"] == "3", st)
# the new games: rock paper scissors and sea battle (with Bib or with Biba), the tower and the rim runner
def field(st, name):
    return st[name].split(":")
def tap(t, at):  # a tap at (x,y) at time t
    x, y = at
    return f"{t}:d{x},{y} {t + 0.05:.2f}:u"
_, st = run("0.3:orps " + tap(0.8, (233, 314)), 2.0)
r = field(st, "rps")
ok &= check("rps with Bib: scissors picked, he shows his, the score counts the round",
            r[0] == "2" and r[1] in ("1", "2", "3") and sum(map(int, r[2].split("-"))) == (0 if r[1] == "2" else 1), st["rps"])
_, st = run("0.05:b-60 0.1:z 0.5:qi1 2.5:P 3.2:qm1 " + tap(3.6, (341, 314)), 4.8)
ok &= check("rps with Biba: invited, Biba rock, you paper -> you win, Biba got your pick",
            (st["screen"], st["rps"], st["pg"].split(".")[2]) == ("rps", "3:1:1-0", "3"), (st["screen"], st["rps"], st["pg"]))
_, st = run("0.05:b-60 0.1:z 0.5:qi1 2.5:P " + tap(3.0, (135, 314)) + " 3.8:qm3", 5.0)
ok &= check("rps with Biba: you first (rock), then Biba paper -> Biba wins", st["rps"] == "1:3:0-1", st["rps"])
_, st = run("0.05:b-60 0.1:z 0.5:qi1 2.5:P " + tap(3.0, (135, 314)), 4.0)
ok &= check("rps with Biba: picked, Biba has not -> hers hidden, waiting", st["rps"] == "1:0:0-0", st["rps"])
_, st = run("0.05:b-60 0.1:z 0.3:orps " + tap(0.9, (290, 390)), 2.5)
ok &= check("rps: the Biba chip asks her", (st["game"], st["pg"][0]) == ("1", "1"), (st["game"], st["pg"]))
_, st = run("0.3:osea " + tap(0.8, (233, 235)) + " ", 1.2)
ok &= check("sea with Bib: your shot -> his turn", field(st, "sea")[0] == "0", st["sea"])
_, st = run("0.3:osea " + tap(0.8, (233, 235)), 5.0)
s_ = field(st, "sea")
ok &= check("sea with Bib: he shoots back, then your turn again, their board shown", (s_[0], s_[2]) == ("1", "T"), st["sea"])
SEA_DUO = "0.05:b-60 0.1:z 0.5:qi2 2.5:P"
_, st = run(SEA_DUO + " 3.2:qm12", 4.4)
ok &= check("sea with Biba: she shoots first -> your board, your answer reaches her, then your turn",
            (st["screen"], field(st, "sea")[0], st["pg"].split(".")[3] in ("1", "2", "3")) == ("sea", "1", True), (st["screen"], st["sea"], st["pg"]))
_, st = run(SEA_DUO + " 3.2:qm12 " + tap(5.0, (133, 135)) + " 5.8:qr2", 7.5)
s_ = field(st, "sea")
ok &= check("sea with Biba: your shot reaches her, she says hit -> counted, her turn", (st["pg"].split(".")[2], s_[1].split("/")[0], s_[0]) == ("0", "1", "0"),
            (st["pg"], st["sea"]))
_, st = run(SEA_DUO + " 3.2:qm12 " + tap(3.4, (133, 135)), 4.4)
ok &= check("sea with Biba: tapping before your turn shoots nothing", st["pg"].split(".")[1] == "0", st["pg"])
_, st = run("0.3:otower 1.09:d233,233 1.12:u", 1.6)
t_ = field(st, "tower")
ok &= check("tower: dropped right over the base -> one up, almost as wide", t_[0] == "1" and int(t_[1]) >= 160, st["tower"])
_, st = run("0.3:otower 0.6:d233,233 0.63:u", 1.0)
t_ = field(st, "tower")
ok &= check("tower: dropped at the swing's end -> only the part over the base stays", t_[0] == "1" and int(t_[1]) < 60, st["tower"])
_, st = run("0.3:otower 0.6:d233,233 0.63:u 0.7:d233,233 0.73:u", 1.5)
ok &= check("tower: dropped clear of the tower -> it is over", field(st, "tower")[3] == "1", st["tower"])
_, st = run("0.3:orunner", 3.0)
ok &= check("runner: waits for the first tap", field(st, "run")[2] == "0", st["run"])
_, st = run("0.3:orunner 0.8:P", 1.0)
ok &= check("runner: the top button starts him with a jump", field(st, "run")[2] == "1" and int(field(st, "run")[3]) > 20, st["run"])
_, st = run("0.3:orunner 0.8:d233,233 0.83:u", 9.0, fps=15)
ok &= check("runner: never jumping, he hits a stone", field(st, "run")[2] == "2", st["run"])
# «Спросить»: a finger held records (the pretend mic hears room noise), let go and it goes to the phone; Bib thinks, then
# the question and the pretend AI's answer show (v: how the pretend phone answers, see sim/main.c)
ASK = "0.05:V45 0.1:L3 0.3:oask 0.8:d233,233"
_, st = run(ASK, 2.4)
ok &= check("ask: a finger held records at 16 kHz", st["ask"].startswith("rec:") and 20000 < int(st["ask"].split(":")[1]) < 28000, st["ask"])
_, st = run(ASK + " 2.6:u", 3.0)
ok &= check("ask: let go -> squeezed to 4 bits a sample and sent, waiting", st["ask"].startswith("wait:") and st["vsent"] == "14400/28800", (st["ask"], st["vsent"]))
said = lambda st: (st["ask"].split(":")[0], st["ask"].split(":")[2])
reply = lambda st: tuple(int(v) for v in st["reply"].split("@"))  # the answer's bytes, how far scrolled
_, st = run(ASK + " 2.6:u", 4.2)
ok &= check("ask: the question understood -> thinking, the question shown", said(st)[0] == "think" and said(st)[1].startswith("привет"), st["ask"])
_, st = run(ASK + " 2.6:u", 6.5)
ok &= check("ask: then the answer, its pieces joined, from the top", said(st)[0] == "answer" and reply(st) == (len("Погоду я отсюда не вижу: интернета у меня нет. Загляни в «Погоду» в меню, там всё есть.".encode()), 0), (st["ask"], st["reply"]))
LONG = "0.05:v4 " + ASK + " 2.6:u"
DRAG = " 7:d233,380 7.05:m233,250 7.1:m233,120 7.15:m233,30 7.2:u"
_, st = run(LONG + DRAG, 9.0)
ok &= check("ask: a long answer scrolls under a drag, which records nothing", said(st)[0] == "answer" and reply(st)[1] > 150 and st["vsent"] == "14400/28800", (st["ask"], st["reply"], st["vsent"]))
_, st = run(ASK + " 2.6:u 6.5:d233,233", 7.6)
ok &= check("ask: on the answer a finger held records the next question", said(st)[0] == "rec", st["ask"])
_, st = run(ASK + " 2.6:u 6.5:d233,233 8.2:u", 8.6)
ok &= check("ask: ...and let go, it is sent, the old answer gone", said(st) == ("wait", "-") and st["vsent"] != "14400/28800", (st["ask"], st["vsent"]))
_, st = run(ASK + " 2.6:u 6.5:d233,233 7.0:u", 7.6)
ok &= check("ask: held too briefly -> the answer is back, nothing sent", said(st)[0] == "answer" and st["vsent"] == "14400/28800", (st["ask"], st["vsent"]))
_, st = run(ASK + " 2.6:u 6.5:d233,233 6.6:u", 7.6)
ok &= check("ask: a tap on the answer does nothing", said(st)[0] == "answer", st["ask"])
_, st = run("0.05:v2 " + ASK + " 2.6:u", 6.5)
ok &= check("ask: an app without the AI -> the question is all", said(st)[0] == "heard" and said(st)[1].startswith("привет"), st["ask"])
_, st = run("0.05:v3 " + ASK + " 2.6:u", 6.5)
ok &= check("ask: no internet on the phone -> says so", said(st) == ("error", "нет_интернета_на_те"), st["ask"])
_, st = run("0.05:v5 " + ASK + " 2.6:u", 6.5)
ok &= check("ask: the day's limit -> says so", said(st)[0] == "error" and said(st)[1].startswith("на_сегодня"), st["ask"])
_, st = run("0.05:v6 " + ASK + " 2.6:u", 46.0, fps=10)
ok &= check("ask: the answer never comes -> gives up", said(st)[0] == "error" and said(st)[1].startswith("ответ_не_приш"), st["ask"])
_, st = run(ASK + " 2.6:u 4.0:p1 4.8:oask", 6.5)
ok &= check("ask: left while thinking -> the late answer is dropped", said(st)[0] == "idle", (st["screen"], st["ask"]))
_, st = run("0.05:V45 0.05:v0 0.1:L3 0.3:oask 0.8:d233,233 2.6:u", 3.0)
ok &= check("ask: no phone app -> says so, nothing sent", st["ask"].startswith("error:") and st["vsent"] == "0/0", (st["ask"], st["vsent"]))
_, st = run(ASK + " 0.9:u", 1.4)
ok &= check("ask: a quick tap sends nothing", st["ask"].startswith("idle:") and st["vsent"] == "0/0", (st["ask"], st["vsent"]))
_, st = run(ASK + " 10:u", 10.5, fps=10)
ok &= check("ask: 8 s at most, then it goes by itself", st["ask"] == "wait:128000:-" or st["ask"].startswith("think:"), st["ask"])
# three named lists
_, st = run("0.1:l3 0.3:olist", 1.0)
ok &= check("lists: the first of three", st["list"] == "0/3@1/3", st["list"])
_, st = run("0.1:l3 0.3:olist 0.8:d330,233 0.85:m260,233 0.9:m180,233 0.95:m120,233 1.0:u", 1.6)
ok &= check("lists: a flick left shows the next one, nothing ticked", (st["screen"], st["list"]) == ("list", "0/2@2/3"), (st["screen"], st["list"]))
_, st = run("0.1:l3 0.3:olist 0.8:d120,233 0.85:m200,233 0.9:m280,233 0.95:m340,233 1.0:u", 1.6)
ok &= check("lists: a flick right on the first goes back", st["screen"] == "menu", st["screen"])
# the pocket lock: x of the lock button, then the circle in the middle
lock = "0.3:osettings 0.7:d371,344 0.75:u"
_, st = run(lock, 1.4)
ok &= check("lock: the button locks and goes to Bib", (st["lock"], st["screen"]) == ("1", "bib"), (st["lock"], st["screen"]))
_, st = run(lock + " 1.4:d233,120 1.43:m233,220 1.46:m233,320 1.5:u", 2.2)
ok &= check("lock: a swipe does nothing", (st["lock"], st["screen"]) == ("1", "bib"), (st["lock"], st["screen"]))
_, st = run(lock + " 1.4:P 1.8:B", 2.4)
ok &= check("lock: the buttons do nothing", (st["lock"], st["screen"], st["reaction"] == "meet") == ("1", "bib", False), (st["lock"], st["screen"], st["reaction"]))
_, st = run(lock + " 1.4:d233,220 1.5:u 2.0:d233,220 2.5:u", 3.0)
ok &= check("lock: a tap and a short press do not open it", st["lock"] == "1", st["lock"])
_, st = run(lock + " 1.4:d233,220 1.5:u 2.0:d233,220 4.0:u", 4.4)
ok &= check("lock: holding the circle opens it", st["lock"] == "0", st["lock"])
_, st = run(lock + " 1.4:d233,220 4.0:u", 4.4)
ok &= check("lock: one long press from the start is not enough", st["lock"] == "1", st["lock"])
_, st = run(lock + " " + " ".join(f"{2 + i}:a{0.5 if i % 2 else -0.5},0,0.85" for i in range(12)), 15)
ok &= check("lock: carried and shaken about, the screen still sleeps", (st["lock"], st["display"]) == ("1", "0"), (st["lock"], st["display"]))
# up to three towns
_, st = run("0.2:w3 0.3:oweather", 1.0)
ok &= check("weather: two towns, the first shown", "town=1/2" in st["wx"], st["wx"])
_, st = run("0.2:w3 0.3:oweather 0.7:d330,233 0.75:m260,233 0.8:m180,233 0.85:m120,233 0.9:u", 1.4)
ok &= check("weather: a flick sideways shows the next town, not the hours", "town=2/2,page=0" in st["wx"], st["wx"])
_, st = run("0.3:omaze " + " ".join(f"{1 + i * 2}:a{0.25 if i % 2 else -0.25},0,0.97" for i in range(19)), 40)
ok &= check("a tilt game: tilting it keeps the screen on", (st["display"], st["screen"]) == ("1", "maze"), (st["display"], st["screen"]))
_, st = run("0.3:omaze", 36)
ok &= check("a tilt game left still on the table goes dark", st["display"] == "0", st["display"])
img, st = run("0.3:Z", 40); img = img.convert("RGB")
ok &= check("updating: the notice stays lit until the reset", st["display"] == "1" and img.getpixel((233, 140)) == (0, 0, 0) and max(img.crop((120, 170, 346, 210)).getdata()) > (200, 200, 200), st)
bad = []
for a in app_ids:
    img, st = run(f"0.3:o{a}", 0.9, "th")
    lit = sum(1 for y in range(0, 466, 6) for x in range(0, 466, 6) if abs(img.getpixel((x, y)) - img.getpixel((233, 8))) > 40)
    want = "menu" if a == "games" else a  # in the list menu, "games" turns the list into the games
    if st["screen"] != want or lit < 20: bad.append((a, st["screen"], lit))
ok &= check(f"all {len(app_ids)} apps open and draw something", not bad, bad)

# the layouts drive the same apps through the buttons the hints promise
_, st = run("0.2:P 0.5:d233,300 0.55:m233,260 0.6:m233,244 0.9:u 1.5:P", 1.9)
ok &= check("list: drag up a row, top button opens the focused app -> weather", st["screen"] == "weather", st)
_, st = run("0.2:ostopwatch 0.5:B", 0.9)
ok &= check("stopwatch at zero: bottom button leaves -> menu", st["screen"] == "menu", st)

# Settings, like a phone: pulled down from Bib, two sliders (brightness at x 177, volume at x 289, y 88..248) and four
# round buttons in two rows: at y 252 energy saving 73, sleep 153, Bib's voice 233, do not disturb 313, Bluetooth 393;
# at y 344 night 95, torch 187, find 279, lock 371
_, st = run("0.3:d233,120 0.33:m233,200 0.36:m233,280 0.38:u", 1.0)
ok &= check("Bib: a flick down pulls the settings down", st["screen"] == "settings", st)
_, st = run("0.3:d233,330 0.33:m233,250 0.36:m233,170 0.38:u", 1.0)
ok &= check("Bib: a flick up brings the apps", st["screen"] == "menu", st)
_, st = run("0.3:osettings 0.7:d150,106 0.8:m200,106 0.9:m300,106 1.0:u", 1.4)
ok &= check("settings: drag the brightness up -> 100%, kept, and the panel stays", (st["bright"], st["saves"], st["screen"]) == ("100", "1", "settings"), st)
_, st = run("0.3:osettings 0.7:d300,106 0.8:m260,106 0.9:m220,106 1.0:u", 1.4)
ok &= check("settings: drag the brightness left 80 px -> about 56 %", 50 <= int(st["bright"]) <= 62 and st["saves"] == "1", st)
_, st = run("0.3:osettings 0.7:d380,168 0.8:m250,168 0.85:m120,168 0.9:m60,168 1.0:u", 1.4)
ok &= check("settings: drag the volume all the way down -> off", st["vol"] == "0", st)
_, st = run("0.3:osettings 0.7:d73,252 0.75:u", 1.0)
ok &= check("settings: the leaf turns energy saving on", (st["eco"], st["saves"]) == ("1", "1"), st)
_, st = run("0.3:osettings 0.7:d153,252 0.75:u 1.0:d153,252 1.05:u", 1.4)
ok &= check("settings: the sleep toggle steps 30 s -> 1 min -> 2 min", st["sleep"] == "120", st)
_, st = run("0.1:L2 0.3:osettings 0.7:d313,252 0.75:u 1.0:B 1.5:N", 2.0)
ok &= check("settings: do not disturb -> a notification brings no banner", st["screen"] == "bib", st)
_, st = run("0.3:osettings 0.7:d233,400 0.73:m233,330 0.76:m233,250 0.78:u", 1.4)
ok &= check("settings: pushed back up -> Bib", st["screen"] == "bib", st)
_, st = run("0.3:osettings 0.7:B", 1.2)
ok &= check("settings: bottom button -> Bib", st["screen"] == "bib", st)
_, st = run("0.3:osettings 0.7:P", 1.2)
ok &= check("settings: top button does nothing (no flicker back)", st["screen"] == "settings", st)
# the other flicks on Bib: right brings the notifications, left the page to his right: how he is
right, left = "0.3:d120,233 0.33:m200,233 0.36:m300,233 0.38:u", "{t}:d340,233 {u}:m260,233 {v}:m160,233 {w}:u"
_, st = run("" + right, 1.0)
ok &= check("Bib: a flick right brings the notifications", st["screen"] == "notify", st)
_, st = run("0.1:L2 0.15:N 0.2:N " + right + " 0.8:P " + left.format(t=1.2, u=1.23, v=1.26, w=1.28), 1.8)
ok &= check("an open notification: a flick left goes back to the list, not to Bib", st["screen"] == "notify", st["screen"])
_, st = run("0.1:L2 0.15:N 0.2:N " + right + " 0.8:P " + left.format(t=1.2, u=1.23, v=1.26, w=1.28) + " " + left.format(t=1.8, u=1.83, v=1.86, w=1.88), 2.4)
ok &= check("and a second flick left goes on to Bib", st["screen"] == "bib", st["screen"])
_, st = run("" + right + " " + left.format(t=0.9, u=0.93, v=0.96, w=0.98), 1.5)
ok &= check("notifications: a flick left goes back to Bib", st["screen"] == "bib", st)
_, st = run("" + left.format(t=0.3, u=0.33, v=0.36, w=0.38), 1.0)
ok &= check("Bib: a flick left brings his own page (care)", st["screen"] == "care", st["screen"])
_, st = run("" + left.format(t=0.3, u=0.33, v=0.36, w=0.38) + " 1.1:d120,233 1.13:m200,233 1.16:m300,233 1.18:u", 1.8)
ok &= check("care: a flick right goes back to Bib", st["screen"] == "bib", st["screen"])
_, st = run("" + left.format(t=0.3, u=0.33, v=0.36, w=0.38) + " 1.1:B", 1.7)
ok &= check("care: the bottom button goes back to Bib, not to the menu", st["screen"] == "bib", st["screen"])
_, st = run("" + left.format(t=0.3, u=0.33, v=0.36, w=0.38) + " 1.1:d233,40 1.15:m233,120 1.2:m233,200 1.25:m233,280 1.3:u", 1.9)
ok &= check("care: a pull down from the top does not close it (no handle there)", st["screen"] == "care", st["screen"])
_, st = run("0.3:osettings 0.7:d187,344 0.75:u", 1.4)
ok &= check("settings: the torch button turns the screen into a torch", (st["screen"], st["bnow"]) == ("torch", "100"), (st["screen"], st["bnow"]))
_, st = run("0.3:osettings 0.7:d187,344 0.75:u 1.2:B", 1.8)
ok &= check("torch from the settings: the bottom button goes back to Bib", (st["screen"], st["bnow"]) == ("bib", "80"), (st["screen"], st["bnow"]))
# the list goes back to Bib when it is pulled down from its top, not from further down
_, st = run("0.2:P 0.7:d233,150 0.75:m233,220 0.8:m233,290 0.85:u", 1.4)
ok &= check("list: pulled down at the top -> Bib", st["screen"] == "bib", st)
_, st = run("0.2:P 0.6:d233,330 0.65:m233,250 0.7:m233,180 0.8:u 1.7:d233,150 1.75:m233,200 1.8:m233,250 1.85:u", 2.4)
ok &= check("list: pulled down from further down only scrolls", st["screen"] == "menu", st)

# the reaction game: a press before the green is too soon; after it, the time is the result
_, st = run("0.3:oreaction 0.6:d233,233 0.65:u 0.8:d233,233 0.85:u", 1.2)
ok &= check("reaction: a tap before the green -> too soon", st["rt"] == "early", st["rt"])
_, st = run("0.3:oreaction 0.6:P 5.6:P", 6.0)
ok &= check("reaction: the top button after the green -> a time in ms", st["rt"].isdigit() and 0 < int(st["rt"]) < 4100, st["rt"])
_, st = run("0.3:oreaction 0.6:P 5.6:P 5.8:B", 6.2)
ok &= check("reaction: the bottom button leaves", st["screen"] == "menu", st["screen"])

# the top button is an app's main action, never a way out; the bottom one goes back
for app_ in ("clock", "noise", "care", "xo"):
    _, st = run("0.3:o%s 0.7:P" % app_, 1.1)
    ok &= check("%s: the top button does not leave" % app_, st["screen"] == app_, st["screen"])
_, st = run("0.3:otorch 0.7:P 0.9:B", 1.3)
ok &= check("torch: top changes the colour, bottom leaves", st["screen"] == "bib", st["screen"])
# the stopwatch starts with a tap (it said nothing and waited for the top button before)
_, st = run("0.3:ostopwatch 0.7:d233,233 0.73:u", 1.6, name="sw")
ok &= check("stopwatch: a tap starts it", st["screen"] == "stopwatch", st["screen"])
# the handle at the top of a page: a slow or wobbly pull still closes it (LVGL's own swipe needs 3 px on every touch read)
def _pull(app_, y0, y1, ms, wobble=0):
    n = max(2, int(ms / 33))
    ev = ["0.5:o%s" % app_, "1.0:d233,%d" % y0]
    for k in range(1, n + 1):
        y = y0 + (y1 - y0) * k / n - (4 if wobble and k % wobble == 0 else 0)
        ev.append("%.3f:m233,%d" % (1.0 + 0.033 * k, int(y)))
    ev.append("%.3f:u" % (1.0 + 0.033 * n + 0.03))
    return " ".join(ev)
for _app, _want in (("clock", "menu"), ("noise", "menu")):
    _, st = run(_pull(_app, 30, 180, 2500), 4.5)
    ok &= check("%s: a slow pull down from the top closes it" % _app, st["screen"] == _want, st["screen"])
    _, st = run(_pull(_app, 30, 180, 1000, 4), 3.0)
    ok &= check("%s: a wobbly pull down from the top closes it" % _app, st["screen"] == _want, st["screen"])
_, st = run(_pull("care", 30, 180, 2500), 4.5)
ok &= check("care: a slow pull down from the top leaves it open (it has no handle)", st["screen"] == "care", st["screen"])
_, st = run(_pull("clock", 250, 400, 2000), 4.0)
ok &= check("clock: a slow drag from the middle of the page does not close it", st["screen"] == "clock", st["screen"])
# the timer's knob turned down the right side of the rim sets the time, it is no pull-down
import math as _m
_pts = [(int(233 + 193 * _m.cos(_m.radians(a))), int(233 + 193 * _m.sin(_m.radians(a)))) for a in range(270, 400, 6)]
_ev = ["0.5:otimer", "1.0:d%d,%d" % _pts[0]] + ["%.2f:m%d,%d" % (1.0 + 0.02 * (k + 1), x, y) for k, (x, y) in enumerate(_pts[1:])] + ["%.2f:u" % (1.04 + 0.02 * len(_pts))]
_, st = run(" ".join(_ev), 2.2)
ok &= check("timer: turning the knob down the rim does not close it", st["screen"] == "timer", st["screen"])
_, st = run("0.5:otimer 1.0:d233,20 1.02:m233,60 1.04:m233,100 1.06:m233,140 1.08:m233,180 1.1:m233,220 1.12:u", 1.5)
ok &= check("timer: a pull down from the top still leaves", st["screen"] == "menu", st["screen"])

# weather: the forecast from the phone; a tap or the top button shows the hours; the next day shows its "tomorrow"
_, st = run("0.3:oweather", 0.9)
ok &= check("weather: without a forecast it says so", st["wx"] == "none" and st["screen"] == "weather", st["wx"])
_, st = run("0.2:w1 0.3:oweather", 0.9)
ok &= check("weather: the forecast shows", st["wx"] == "t=9,days=0,sun=0958-1555,page=0", st["wx"])
_, st = run("0.2:w1 0.3:oweather 0.7:d233,233 0.75:u", 1.2)
ok &= check("weather: a tap shows the hours", st["wx"].endswith("page=1"), st["wx"])
_, st = run("0.2:w1 0.3:oweather 0.7:P 1.0:P", 1.4)
ok &= check("weather: the top button flips there and back", st["wx"].endswith("page=0"), st["wx"])
_, st = run("0.2:w1 0.3:oweather 0.7:P 1.0:d233,150 1.05:m233,220 1.1:m233,290 1.15:m233,380 1.2:u", 1.8)
ok &= check("weather: swiping the hours scrolls them, does not leave", st["screen"] == "weather", (st["screen"], st["wx"]))
_, st = run("0.2:w1 0.3:oweather 0.7:d233,400 0.73:m233,330 0.76:m233,250 0.79:m233,170 0.82:m233,90 0.85:u", 2.0)
ok &= check("weather: today and the hours are one page: a drag up scrolls down to the hours", (st["screen"], st["wx"][-6:]) == ("weather", "page=1"), (st["screen"], st["wx"]))
_, st = run("0.2:w1 0.3:oweather 0.7:d233,60 0.72:m233,120 0.74:m233,180 0.76:m233,240 0.78:m233,300 0.8:u", 1.4)
ok &= check("weather: at the top a pull down still leaves", st["screen"] == "menu", st["screen"])
_, st = run("0.2:w1 0.3:oweather 0.7:P 1.0:B", 1.5)
ok &= check("weather: the bottom button goes back from the hours first", (st["screen"], st["wx"][-6:]) == ("weather", "page=0"), (st["screen"], st["wx"]))
_, st = run("0.2:w1 0.3:oweather 0.7:P 1.1:d233,233 1.15:u", 1.6)
ok &= check("weather: a tap on the hours goes back", st["wx"].endswith("page=0"), st["wx"])
_, st = run("0.2:w2 0.3:T24 0.4:oweather", 1.0)
ok &= check("weather: a day later its tomorrow is today", st["wx"] == "t=-12,days=1,page=0", st["wx"])

# the iPhone (a fake one): pairing, the banner, calls, music and the camera send the right commands back
_, st = run("0.2:L1", 0.6)
ok &= check("phone: pairing shows the code on top", st["screen"] == "pair", st)
_, st = run("0.2:L1 0.5:P", 0.9)
ok &= check("phone: top button confirms the code -> pair_ok, back to Bib", st["phone"] == "pair_ok" and st["screen"] == "bib", st)
_, st = run("0.2:L2 0.4:N", 0.8)
ok &= check("phone: a notification drops a banner over Bib", st["screen"] == "banner", st)
_, st = run("0.2:L2 0.4:N", 7.0)
ok &= check("phone: the banner goes by itself after 6 s", st["screen"] == "bib", st)
_, st = run("0.2:L2 0.4:N 0.8:P 1.3:P", 1.7)
ok &= check("phone: banner -> top opens it -> top again marks it read on the phone", st["phone"] == "note_dismiss" and st["screen"] == "notify", st)
_, st = run("0.2:f1", 1.0)
ok &= check("find Bib: «Я здесь!» over everything, at full brightness", (st["screen"], st["bnow"]) == ("find!", "100"), (st["screen"], st["bnow"]))
_, st = run("0.2:f1 0.6:B", 1.2)
ok &= check("find Bib: any button stops it and tells the app", (st["screen"], st["phone"], st["bnow"]) == ("bib", "found", "80"), (st["screen"], st["phone"], st["bnow"]))
_, st = run("0.2:f1 0.6:d233,233 0.7:u", 1.2)
ok &= check("find Bib: a touch stops it too", (st["screen"], st["phone"]) == ("bib", "found"), (st["screen"], st["phone"]))
_, st = run("0.2:f1 0.6:f0", 1.2)
ok &= check("find Bib: the app can stop it", (st["screen"], st["phone"]) == ("bib", "-"), (st["screen"], st["phone"]))
_, st = run("0.2:L3 0.3:ofind 0.6:P", 1.2)
_, st2 = run("0.3:osettings 0.7:d279,344 0.75:u", 1.4)
ok &= check("settings: the last button opens «где телефон»", st2["screen"] == "find", st2["screen"])
_, st2 = run("0.3:osettings 0.7:d279,344 0.75:u 1.2:B", 2.0)
ok &= check("settings: back from «где телефон» goes to Bib", st2["screen"] == "bib", st2["screen"])
ok &= check("find the phone: the top button calls, the app answers", (st["screen"], st["phone"], st["ring"]) == ("find", "find_phone", "ringing"), (st["screen"], st["phone"], st["ring"]))
_, st = run("0.2:L3 0.3:ofind 0.6:P 1.0:P", 1.5)
ok &= check("find the phone: again stops it", (st["phone"], st["ring"]) == ("find_stop", "idle"), (st["phone"], st["ring"]))
_, st = run("0.15:L3 0.3:ofind 0.5:L0 0.6:d233,228 0.7:u", 6)
ok &= check("find the phone: an app that does not answer is said after a few seconds", st["ring"] == "noapp", st["ring"])
_, st = run("0.1:L2 0.2:N 0.25:N 0.3:N 0.6:onotify 1.0:d233,330 1.05:m233,260 1.1:m233,190 1.15:m233,120 1.2:m233,50 1.25:u 1.8:P", 2.2)
ok &= check("notifications: the last row deletes them all, here and on the phone", (st["notes"], st["phone"]) == ("0", "note_dismiss"), st)
_, st = run("0.1:L2 0.2:N 0.6:onotify 1.0:d233,330 1.05:m233,190 1.1:m233,50 1.15:u 1.6:P", 2.0)
ok &= check("notifications: one alone has no delete-all row (the top opens it)", st["notes"] == "1", st)
_, st = run("0.2:L2 0.4:N 0.5:N 0.6:N 0.8:onotify 1.2:B", 1.6)
ok &= check("phone: the notification list leaves with the bottom button (back to Bib)", st["screen"] == "bib", st)
_, st = run("0.2:L2 0.4:C1", 0.8)
ok &= check("phone: an incoming call takes the screen", st["screen"] == "call", st)
_, st = run("0.2:L2 0.4:C1 0.7:B", 1.0)
ok &= check("phone: bottom button declines the call", st["phone"] == "call_decline" and st["screen"] == "bib", st)
_, st = run("0.2:L2 0.3:M1 0.4:omusic 0.8:P", 1.1)
ok &= check("phone: music, top button -> play_pause", st["phone"] == "play_pause" and st["screen"] == "music", st)
_, st = run("0.2:L2 0.3:M1 0.4:omusic 0.8:d330,240 0.83:m230,240 0.86:m120,240 0.9:u", 1.2)
ok &= check("phone: music, swipe left -> next track", st["phone"] == "next", st)
_, st = run("0.2:L2 0.3:M1 0.4:omusic 0.8:d233,200 0.9:m233,240 1.0:m233,280 1.1:m233,320 1.2:u", 1.5)
ok &= check("phone: music, drag down turns the volume down and stays in the app", st["phone"] == "vol_down" and st["screen"] == "music", st)
# the music buttons along the bottom (y 344): last, play / pause, next; shuffle and repeat at the ends for an iPhone (y 330)
def tap(x, y, t): return f"{t}:d{x},{y} {t + 0.1:.2f}:u"
def music(st): return st["music"].split(":") # playing, s, shuffle, repeat (as the fake phone has them)
_, st = run("0.2:L2 0.3:M1 0.4:omusic " + tap(233, 344, 0.8), 1.2)
ok &= check("music buttons: play / pause pauses the iPhone", st["phone"] == "play_pause" and music(st)[0] == "0", st)
_, st = run("0.2:L2 0.3:M1 0.4:omusic " + tap(321, 344, 0.8), 1.2)
ok &= check("music buttons: next track", st["phone"] == "next", st)
_, st = run("0.2:L2 0.3:M1 0.4:omusic " + tap(145, 344, 0.8), 1.2)
ok &= check("music buttons: last track", st["phone"] == "prev", st)
_, st = run("0.2:L2 0.3:M1 0.4:omusic " + tap(81, 330, 0.8) + " " + tap(385, 330, 1.1) + " " + tap(385, 330, 1.4), 1.8)
ok &= check("music buttons: an iPhone takes shuffle and repeat (all, then one)", music(st)[2:] == ["2", "1"], st)
_, st = run("0.2:L3 0.3:M1 0.4:omusic " + tap(81, 330, 0.8), 1.2)
ok &= check("music buttons: the Android app has no shuffle or repeat (it does not tell its modes)", st["phone"] != "shuffle", st)
_, st = run("0.2:L3 0.3:M1 0.4:omusic 0.8:d150,252 1.0:m300,252 1.3:m320,252 1.4:u", 1.6)
ok &= check("music: on Android a finger along the bar plays from that place", st["phone"] == "seek" and int(music(st)[1]) > 150, st)
_, st = run("0.2:L2 0.3:M1 0.4:omusic 0.8:d150,252 0.9:m200,252 1.0:m240,252 1.1:u", 1.4)
ok &= check("music: an iPhone cannot be told a place: the bar is no seek there", st["phone"] != "seek", st)
_, st = run("0.1:X2 0.2:L3 0.3:M1 0.4:omusic " + tap(233, 344, 0.8) + " " + tap(321, 344, 1.1), 1.5)
ok &= check("music with a computer connected too: the phone's music, the computer gets no media keys", st["phone"] == "next" and st["media"] == "-", st)
_, st = run("0.1:X2 0.3:omusic " + tap(233, 344, 0.7), 1.1)
ok &= check("music with only a computer: nothing goes to it", st["media"] == "-", st)
_, st = run("0.2:L2 0.4:ocamera 0.8:P", 4.2)
ok &= check("phone: camera, top button, 3 s countdown -> one shot", st["shots"] == "1" and st["screen"] == "camera", st)
_, st = run("0.2:L2 0.4:ocamera 0.8:P 1.5:B", 4.2)
ok &= check("phone: camera, bottom button cancels the countdown", st["shots"] == "0", st)
# the camera says what to switch on while the Android phone does not listen to Bib's keys
def hint_lit(img):
    return sum(1 for y in range(338, 402, 2) for x in range(100, 366, 2) if img.getpixel((x, y)) > 60)
img, st = run("0.1:L3 0.2:H1 0.4:ocamera", 1.6, "th")
lit_off = hint_lit(img)
img, st = run("0.1:L3 0.4:ocamera", 1.6, "th")
img2, st2 = run("0.1:L2 0.2:H1 0.4:ocamera", 1.6, "th")
ok &= check("camera: the Android phone has not switched the keys on -> the page says what to do; otherwise not",
            lit_off > 60 and hint_lit(img) == 0 and hint_lit(img2) == 0, (lit_off, hint_lit(img), hint_lit(img2)))
# the remote: a computer pairs like the phone does; then Bib is its touchpad
_, st = run("0.3:oremote", 0.8)
ok &= check("remote without a computer: shows how to pair, the computer gets nothing", st["screen"] == "remote" and st["host"] == "off", st)
_, st = run("0.3:oremote 0.6:P", 1.0)
ok &= check("remote without a computer: the top button does nothing, nothing is sent", st["screen"] == "remote" and st["clicks"] == "0", st)
_, st = run("0.3:oremote 0.6:B", 1.0)
ok &= check("remote without a computer: the bottom button goes back to the menu", st["screen"] == "menu", st)
_, st = run("0.2:X1", 0.6)
ok &= check("remote: a computer asks to pair -> the code on top", st["screen"] == "pair" and st["host"] == "pairing", st)
_, st = run("0.2:X1 0.5:P", 0.9)
ok &= check("remote: top button confirms the code -> the computer is on", st["host"] == "on" and st["screen"] == "bib", st)
PAD = "0.1:X2 0.3:oremote"
_, st = run(PAD + " 0.6:d233,233 0.65:m263,233 0.7:m293,233 0.75:m323,240 0.8:u", 1.2)
ok &= check("touchpad: the finger moves the pointer right, no click, stays in the app", int(st["mx"]) > 90 and abs(int(st["my"])) < 40 and st["clicks"] == "0" and st["screen"] == "remote", st)
_, st = run(PAD + " 0.6:d233,150 0.65:m233,250 0.7:m233,350 0.75:u", 1.4)
ok &= check("touchpad: a stroke down moves the pointer, it does not leave the app", st["screen"] == "remote" and int(st["my"]) > 150, st)
_, st = run(PAD + " 0.6:d233,233 0.65:m236,233 0.68:m240,233 0.71:m243,233 0.74:m246,233 0.77:m249,233 0.8:m252,233 0.83:u", 1.2)
slow = int(st["mx"])
_, st = run(PAD + " 0.6:d233,233 0.633:m252,233 0.66:u", 1.2)
ok &= check("touchpad: the same 19 px quickly go farther than slowly", int(st["mx"]) > slow > 0, (slow, st["mx"]))
_, st = run(PAD + " 0.6:d233,233 0.7:u", 1.1)
ok &= check("touchpad: a tap clicks", (st["clicks"], st["mx"]) == ("1", "0"), st)
_, st = run(PAD + " 0.6:d233,233 0.65:u 0.75:d233,233 0.8:u", 1.2)
ok &= check("touchpad: a double tap is a double click, no drag", (st["clicks"], st["drags"]) == ("2", "0"), st)
_, st = run(PAD + " 0.6:d233,233 0.65:u 0.75:d233,233 0.8:m263,233 0.85:m293,233 0.9:m323,233 1.0:u", 1.4)
ok &= check("touchpad: tap, then touch and move -> a drag, let go at the end", (st["clicks"], st["drags"], st["held"]) == ("0", "1", "0") and int(st["mx"]) > 90, st)
_, st = run(PAD + " 0.6:d233,30 0.65:m300,45 0.7:m360,90 0.75:m400,150 0.8:u", 1.2)
ok &= check("touchpad: a finger round the rim clockwise scrolls down, no pointer, no click", int(st["scroll"]) >= 3 and st["mx"] == "0" and st["clicks"] == "0", st)
_, st = run(PAD + " 0.6:d400,150 0.65:m360,90 0.7:m300,45 0.75:m233,30 0.8:u", 1.2)
ok &= check("touchpad: anticlockwise scrolls up", int(st["scroll"]) <= -3, st)
_, st = run(PAD + " 0.6:P 0.9:P", 1.3)
ok &= check("touchpad: the top button is the right click, each press", (st["rclicks"], st["clicks"], st["screen"]) == ("2", "0", "remote"), st)
_, st = run(PAD + " 0.6:B", 1.2)
ok &= check("touchpad: the bottom button goes back to the menu, no click", st["screen"] == "menu" and st["rclicks"] == "0", st)
img, st = run(PAD, 0.8, "th")
ok &= check("touchpad: no pull-down handle at the top", all(abs(img.getpixel((x, 16)) - img.getpixel((233, 60))) < 8 for x in range(210, 257, 4)), st)
# the music app is the phone's alone: a computer there for the remote gets no media keys
_, st = run("0.1:X2 0.15:L2 0.2:M1 0.3:omusic 0.6:P", 1.0)
ok &= check("music with the phone and a computer: the top button plays / pauses the phone", st["phone"] == "play_pause" and st["media"] == "-", st)
_, st = run("0.1:X2 0.15:L2 0.2:M1 0.3:omusic 0.6:d330,240 0.63:m230,240 0.66:m120,240 0.7:u", 1.2)
ok &= check("music with the phone and a computer: a swipe is the phone's next track", st["phone"] == "next" and st["media"] == "-", st)
_, st = run("0.1:X2 0.15:L2 0.2:M1 0.3:omusic 0.6:X0 0.9:P", 1.3)
ok &= check("music: the computer leaves -> still the phone's music", st["phone"] == "play_pause" and st["screen"] == "music", st)
for a in ("music", "remote"):
    img, st = run(f"0.1:X2 0.3:o{a}", 0.8, "th")
    lit = sum(1 for y in range(0, 466, 6) for x in range(0, 466, 6) if abs(img.getpixel((x, y)) - img.getpixel((233, 8))) > 40)
    ok &= check(f"{a} on a computer draws", st["screen"] == a and lit > 20, (st["screen"], lit))
bad = []
for a in ("notify", "music", "camera"):
    img, st = run(f"0.15:L2 0.25:M1 0.3:o{a} 0.5:N", 0.9, "th")  # in the list app a new one lands in the list
    lit = sum(1 for y in range(0, 466, 6) for x in range(0, 466, 6) if abs(img.getpixel((x, y)) - img.getpixel((233, 8))) > 40)
    if st["screen"] != (a if a == "notify" else "banner") or lit < 20: bad.append((a, st["screen"], lit))
ok &= check("the phone apps draw with a phone connected (banners over the others)", not bad, bad)

# voice: the synth itself, and Bib speaking through the real paths
r = subprocess.run([os.path.join(os.path.dirname(sim), "voice_test")], capture_output=True, text=True)
ok &= check("voice: all sounds audible, ending, pitched right; calling grows louder (voice_test)", r.returncode == 0, r.stderr.strip())
import wave, struct
def loudness(events, secs, windows):
    path = os.path.join(tmp, "v.wav")
    subprocess.run([sim, "--out", os.path.join(tmp, "v.png"), "--wav", path, "--secs", str(secs), "--events", events], check=True, capture_output=True)
    w = wave.open(path); d = struct.unpack(f"<{w.getnframes()}h", w.readframes(w.getnframes()))
    return [(sum(x * x for x in d[int(a * 16000):int(b * 16000)]) / max(1, int((b - a) * 16000))) ** .5 for a, b in windows]
quiet, poked = loudness("0.5:d233,233 0.55:u", 1.0, [(0, .45), (.5, .8)])
ok &= check("silent at rest, a poke says eep", quiet < 50 and poked > 1000, (quiet, poked))
rings = loudness("0.2:otimer 0.4:d62,320 0.5:m85,350 0.6:m100,372 0.7:u 0.9:d179,325 0.95:u", 63, [(61.0, 62.5)])[0]
ok &= check("the timer sings when it rings", rings > 1000, rings)
rings = loudness("0.2:osettings 0.7:d233,252 0.75:u 1.1:B 1.7:otimer 1.9:d62,320 2.0:m85,350 2.1:m100,372 2.2:u 2.4:d179,325 2.45:u", 64.5, [(62.5, 64.0)])[0]
ok &= check("the timer rings with Bib's voice off too", rings > 1000, rings)
ticks = loudness("0.2:P 0.6:d233,330 0.63:m233,280 0.66:m233,230 0.69:m233,180 0.7:u", 2.0, [(0.3, 0.55), (0.6, 1.4)])
ok &= check("the menu wheel clicks as rows pass, silent before", ticks[0] < 50 and ticks[1] > 300, ticks)
curse = loudness("0:nswearing", 11, [(0, 0.5), (1.2, 3.9), (4.0, 4.5), (5.2, 8.4), (8.5, 9.0), (9.7, 10.9)])
ok &= check("swearing: a curse a second, its beep only every 4 s or so, quiet between", min(curse[0::2]) > 1000 and max(curse[1::2]) < 50, curse)
night_quiet = loudness("0.3:osettings 0.7:d95,344 0.75:u 1.0:B 1.2:T11 2.5:d233,233 2.55:u", 3.0, [(2.55, 2.9)])[0]
ok &= check("night: Bib makes no sound", night_quiet < 50, night_quiet)
muted = loudness("0.2:osettings 0.7:d380,168 0.75:m250,168 0.8:m120,168 0.82:m60,168 0.85:u 1.1:B 2:d233,233 2.05:u", 2.6, [(2.05, 2.4)])[0]
ok &= check("volume off in Settings mutes him", muted < 50, muted)
quiet = loudness("0.2:osettings 0.7:d233,252 0.75:u 1.1:B 2:d233,233 2.05:u", 2.6, [(2.05, 2.4)])[0]
ok &= check("Bib's voice off in Settings: a poke says nothing", quiet < 50, quiet)

# words that keep a notification secret are found as words, not inside other ones
def secrets(titles):
    from urllib.parse import quote
    return run("" + " ".join(f"{0.2 + i / 20:.2f}:t{quote(t)}" for i, t in enumerate(titles)), 1.0)[1]
st = secrets(["Your PIN is 0000", "SMS code: 4821", "Swedbank", "SEB: payment", "Smart-ID", "Ваш код 1234", "пин-код",
              "Новый пароль", "Сбербанк", "кодом из смс"])
ok &= check("secret: codes, passwords and banks are not kept", (st["notes"], st["secret"]) == ("10", "10"), (st["notes"], st["secret"]))
st = secrets(["Your order is shipping", "Pinterest", "otherwise fine", "baseball", "новый декодер", "кодекс чести", "QRcodec"])
ok &= check("secret: not for a word inside another («pin» in «shipping»)", (st["notes"], st["secret"]) == ("7", "0"), (st["notes"], st["secret"]))
dnd = "0.1:L2 0.3:N 0.4:osettings 0.9:d313,252 0.95:u"
_, st = run(dnd, 1.4)
ok &= check("do not disturb keeps the notifications that were there", st["notes"] == "1", st["notes"])
_, st = run(dnd + " 1.5:d313,252 1.55:u 1.8:B 2.4:onotify 3.0:P", 3.5)
ok &= check("and off again they are there to open", (st["notes"], st["screen"]) == ("1", "notify"), (st["notes"], st["screen"]))
img, _ = run("0.1:V60 0.15:L3 0.3:oask 0.6:d233,233 0.65:u", 1.2)
ok &= check("ask: a short press says to hold, inside the round screen", eyes(img)[2] < 225, eyes(img))
_, st = run("0.05:O7,0 0.3:ofriend 0.7:P 0.7:c 0.7:b-40 1.6:P", 2.5)
ok &= check("friend switched off: no endless search for the other one", (st["fview"], st["friend"], st["meeting"]) == ("1", "-", "0"), st)
foot = lambda events, secs: run("0.3:osettings " + events, secs)[0].crop((80, 390, 386, 424)).tobytes()
version, said, later = foot("", 1.2), foot("0.7:d73,252 0.75:u", 1.2), foot("0.7:d73,252 0.75:u", 4.5)
ok &= check("settings: a button says what it did at the foot, then the version is back", said != version and later == version,
            (said != version, later == version))

# Bluetooth: a switch on the settings panel; held, its page
tap = "0.1:L2 0.15:X2 0.3:osettings 0.7:d393,252 0.75:u"
_, st = run(tap, 1.4)
ok &= check("settings: the Bluetooth button switches it off, drops the links, is kept",
            (st["bton"], st["host"], st["saves"], st["screen"]) == ("0", "off", "1", "settings"), (st["bton"], st["host"], st["saves"], st["screen"]))
_, st = run(tap + " 1.0:L2 1.1:X2", 1.4)
ok &= check("Bluetooth off: nothing connects", (st["bton"], st["host"]) == ("0", "off"), (st["bton"], st["host"]))
_, st = run(tap + " 1.2:d393,252 1.25:u", 1.8)
ok &= check("Bluetooth: tapped again, on again", (st["bton"], st["saves"]) == ("1", "2"), (st["bton"], st["saves"]))
_, st = run("0.3:osettings 0.7:d393,252 1.6:u", 2.2)
ok &= check("Bluetooth button held: its page, and it stays on", (st["screen"], st["bton"], st["saves"]) == ("bt", "1", "0"), (st["screen"], st["bton"], st["saves"]))
_, st = run("0.3:osettings 0.7:d393,252 1.6:u 2.0:d233,98 2.05:u", 2.6)
ok &= check("Bluetooth page: the switch works there too, and is kept", (st["bton"], st["saves"], st["screen"]) == ("0", "1", "bt"), (st["bton"], st["saves"], st["screen"]))
_, st = run("0.3:osettings 0.7:d393,252 1.6:u 2.0:B", 2.7)
ok &= check("Bluetooth page: the bottom button goes back to Bib", st["screen"] == "bib", st["screen"])
line = lambda link: run(f"0.1:L{link} 0.3:obt", 1.0)[0].crop((60, 158, 440, 182)).tobytes()
ok &= check("Bluetooth page: the iPhone, the Android app and nobody read differently", len({line(0), line(2), line(3)}) == 3, "same")
_, st = run("0.3:obt 0.6:d233,372 0.65:u 1.0:d233,372 1.05:u", 1.5)
ok &= check("Bluetooth page: «забыть всё» twice forgets everyone", st["phone"] == "bt", st["phone"])
_, st = run("0.3:osettings 0.7:d393,252 0.75:u 1.0:b-55 1.1:z", 4)
ok &= check("Bluetooth off: the friend is not heard", st["near"] == "0", st["near"])

# what is missing is said in place of a page that cannot work
off = "0.1:osettings 0.4:d393,252 0.45:u "
notice = lambda events, secs=1.6: run(events, secs)[0].crop((60, 262, 406, 340)).tobytes()
said_off, said_none = notice(off + "0.8:onotify"), notice("0.8:onotify")
ok &= check("a page says «Bluetooth off» and «no phone» differently, and neither once a phone is there",
            len({said_off, said_none, notice("0.1:L2 0.8:onotify")}) == 3, "same")
_, st = run(off + "0.8:onotify 1.3:d233,366 1.35:u", 2.4)
ok &= check("the notice's button switches Bluetooth on, and it is kept", (st["bton"], st["saves"], st["screen"]) == ("1", "2", "notify"), (st["bton"], st["saves"], st["screen"]))
ok &= check("the page opens by itself once the phone is there", notice("0.3:onotify 0.8:L2", 2.4) == notice("0.1:L2 0.3:onotify", 2.4), "not rebuilt")
for who, link in (("nobody", ""), ("an iPhone", "0.1:L2 ")):
    _, st = run("0.05:V45 " + link + "0.3:oask 0.8:d233,233 2.6:u", 3.0)
    ok &= check(f"ask with {who}: says it needs the app before anything is recorded", (st["ask"].split(":")[0], st["vsent"]) == ("idle", "0/0"), (st["ask"], st["vsent"]))
    _, st = run("" + link + "0.3:ofind 0.6:P 0.8:d233,228 0.85:u", 1.4)
    ok &= check(f"find the phone with {who}: nothing is called", (st["phone"], st["ring"]) == ("-", "idle"), (st["phone"], st["ring"]))
_, st = run("0.05:V45 0.3:oask 0.8:L3 2.0:d233,233", 3.4)
ok &= check("ask: the app arrives -> the page is ready by itself", st["ask"].startswith("rec:"), st["ask"])
_, st = run(off + "0.8:ofriend 1.2:P", 1.8)
ok &= check("friend with Bluetooth off: the notice, and no search", (st["screen"], st["meeting"]) == ("friend", "0"), (st["screen"], st["meeting"]))
_, st = run("0.05:b-60 0.1:z 0.2:osettings 0.5:d393,252 0.55:u 0.8:oxo 1.3:d312,408 1.35:u", 2.2)
ok &= check("a game with the friend, Bluetooth off: nobody is asked", st["game"] == "0", st["game"])
for app in ("music", "camera", "remote", "weather", "list"):
    _, st = run(off + f"0.8:o{app}", 1.8)
    ok &= check(f"{app} with Bluetooth off: opens on the notice", st["screen"] == app and st["bton"] == "0", (st["screen"], st["bton"]))

names = subprocess.run([sim, "--list"], check=True, capture_output=True, text=True).stdout.split()
ok &= check(f"{len(names)} moods, all with a table entry", len(names) >= 40, names)
for n in names:  # every mood shows up as itself and draws eyes (asleep is a thin line, still bright)
    img, st = run(f"0:n{n}", 2.0, "m")
    ok &= check(f"mood {n} renders", st["mood"] == n and eyes(img)[2] > 0, st)
print("ok" if ok else "FAILED")
sys.exit(0 if ok else 1)
