#!/usr/bin/env python3
"""The panel's short guide for owners (docs/guide.html): what Bib does and how to get each face, with a picture of the face
rendered by the headless simulator (docs/guide/*.png). Run after the faces or the care/play logic change:
    python tools/guide.py [path/to/bibsim]        (build it first: cmake -S sim -B build -G Ninja && cmake --build build)"""
import html
import os
import subprocess
import sys
from PIL import Image, ImageDraw

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
SIM = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build", "bibsim"))
if os.name == "nt" and not SIM.endswith(".exe") and os.path.exists(SIM + ".exe"):
    SIM += ".exe"
OUT = os.path.join(ROOT, "docs", "guide")
SIZE = 220
SHAKEN = "0.3:S 1.9:S 2.5:S 4.1:S 4.7:S 6.3:S"  # three shakes of the page's «Встряхнуть» (1.6 s each)

# (picture, events, seconds, title, how to get it): the picture is a mood name, or a name for the events given
FACES = [
    ("Тронул", [
        ("ouch", "n", 1.0, "Ай!", "Быстро тапни по лицу один раз или подуй на него."),
        ("angry", "n", 2.0, "Злость", "Быстро тапни три раза. Продолжишь — он станет бешеным, красным, а потом заругается: «%$#@!»."),
        ("furious", "n", 2.0, "Бешенство", "Продолжай тыкать после злости."),
        ("rage", "n", 2.0, "Ярость", "Тыкай ещё: глаза красные, он дрожит."),
        ("swearing", "n", 3.5, "Ругается", "Самая верхняя ступень: слышен цензурный писк. Через минуту без тычков он успокоится."),
        ("happy", "n", 1.5, "Радость", "Медленно поглаживай лицо пальцем. Он мурлычет."),
        ("love", "n", 2.0, "Влюблён", "Гладь 3–4 секунды: сердечки в глазах и румянец."),
        ("curious", "n", 1.5, "Любопытство → решает, как к тебе относится", "Нажми нижнюю кнопку на лице. Он сначала любопытный, а потом (по настроению) влюбляется, смущается, подозревает или сердится."),
    ]),
    ("Подвигал", [
        ("dizzy", "n", 2.0, "Кружится голова", "Встряхни один-два раза."),
        ("nauseous", "gag", 9.95, "Тошнит", "Встряхни три раза подряд в течение минуты: он позеленеет, трижды дёрнется, рыгнёт и… получится лужица. Тапни по ней — сотрётся. Потом ещё минуту ему не по себе."),
        ("puzzled", "n", 2.0, "Озадачен", "Переверни его вверх ногами."),
        ("asleep", "n", 2.0, "Спит", "Положи экраном вниз: через секунду экран гаснет. Перевернул обратно — просыпается."),
        ("surprised", "n", 2.5, "Удивлён", "Разбуди его, а потом он ещё посидит сонным минут пятнадцать."),
        ("indignant", "n", 2.0, "Возмущён", "Разбуди его второй раз за 15 минут."),
        ("shocked", "n", 2.0, "Шок", "Уронить или очень громкий хлопок рядом."),
        ("afraid", "n", 2.0, "Страх", "Громкий звук рядом. Он пугливый ещё полминуты."),
    ]),
    ("Кормить и играть", [
        ("hungry", "n", 2.0, "Голоден", "Ему хочется есть, когда «Еда» ниже 35%: умоляющие глаза и слюнка. Покорми его."),
        ("content", "n", 1.5, "Сыт и доволен", "Ем: три куска — это одно кормление. См. «Как покормить» выше."),
        ("refuse", "n", 2.0, "Не хочет есть", "Он сытый (еда выше 85%): отворачивается, мотает головой, а еда падает с экрана."),
        ("happy", "play", 1.5, "Играет", "На странице «Биб» нажми «Играть» и выбери игрушку."),
        ("bored", "n", 2.0, "Наигрался", "Если веселья уже под завязку, он быстро теряет интерес к игрушке."),
        ("no", "n", 2.0, "Нет сил играть", "Энергия почти кончилась: он мотает головой, а «Играть» серая, пока он не выспится."),
    ]),
    ("Время и забота", [
        ("love", "back", 2.0, "Рад, что вернулись", "Появись после нескольких часов, когда он ещё не скучал. Он обрадуется."),
        ("hurt", "n", 2.0, "Обиделся", "Оставь его на много часов (10+) и потрогай — обидится. Поглаживание помирит."),
        ("gloomy", "n", 2.0, "Мрачный, одинокий, скучает", "Не трогай его два-пять дней: лица сменяют друг друга. Поиграй с ним и покорми."),
        ("sleepy", "n", 2.0, "Сонный", "После пробуждения, а также ночью, если мало энергии."),
        ("comfy", "n", 2.0, "Уют", "Минуту на зарядке."),
        ("curious", "walk", 3.0, "Гуляет", "Ходи с ним 15 секунд и больше: любопытный или удивлённый."),
        ("nervous", "n", 2.0, "Нервничает, устал, заболел", "Батарея ниже 20% — нервничает, ниже 10% — устал, ниже 4% — заболел. Поставь на зарядку."),
    ]),
    ("Телефон", [
        ("dismayed", "n", 2.0, "Растерян", "Три и больше уведомлений за 10 секунд."),
        ("yes", "n", 1.5, "Да", "Ответил на звонок на Бибе, или ты выиграла в игре."),
        ("no", "n", 1.5, "Нет", "Отклонил звонок."),
    ]),
]

# little things that are not moods of their own
SPECIAL = {
    "gag": (SHAKEN, 9.95),
    "back": ("0.2:T6 0.8:d233,233 0.85:u", 1.4),
    "play": ("0.2:T8 0.3:Gg 0.6:Gc0", 1.2),
    "walk": ("0.2:W0.6", 20.0),
}
# pictures that need more than a face
EXTRA = [
    ("dream", "0.5:g", 6.0, "Мечтает", "Если с ним ничего не происходит секунд 12, глаза уплывают вверх и появляются пузыри мыслей. Прикоснись — очнётся."),
    ("hic", "0.3:h", 1.03, "Икает", "Бывает сам, редко. Лицо подпрыгивает с «ик». Испугай его: тапни по лицу, хлопни или урони. Или подожди минуту."),
]
EVERYDAY = ["neutral", "skeptical", "cheeky", "amazed", "smug", "cynical", "suspicious", "despondent", "shy", "sad"]
RARE = [("stoned", "Накуренный"), ("pinkeye", "Конъюнктивит")]
NAMES = {"neutral": "спокойный", "skeptical": "скептичный", "cheeky": "дерзкий", "amazed": "изумлён", "smug": "самодовольный",
         "cynical": "циничный", "suspicious": "подозрительный", "despondent": "унылый", "shy": "застенчивый", "comfy": "уютный",
         "bored": "скучает", "sad": "грустит"}


def render(name, events, secs):
    path = os.path.join(OUT, name + ".png")
    subprocess.run([SIM, "--out", path, "--secs", str(secs), "--fps", "20", "--events", events], check=True, capture_output=True)
    im = Image.open(path).convert("RGB")  # the whole round screen
    mask = Image.new("L", im.size, 0)
    ImageDraw.Draw(mask).ellipse((0, 0, im.width - 1, im.height - 1), fill=255)
    out = Image.new("RGB", im.size, (19, 19, 21))
    out.paste(im, mask=mask)
    out = out.resize((SIZE, SIZE), Image.LANCZOS)
    out.save(path, optimize=True)
    return name + ".png"


def face(pic, kind, secs):
    key = pic if kind == "n" else kind
    if kind == "n":
        events, name = f"0.05:n{pic}", pic
    else:
        events, secs = SPECIAL[kind]
        name = pic + "_" + kind
    return render(name, events, secs)


def card(img, title, how):
    return (f'<figure class="face"><img src="guide/{img}" width="{SIZE}" height="{SIZE}" alt="{html.escape(title)}" loading="lazy">'
            f'<figcaption><b>{html.escape(title)}</b><span>{html.escape(how)}</span></figcaption></figure>')


def main():
    os.makedirs(OUT, exist_ok=True)
    sections = []
    for title, items in FACES:
        cards = [card(face(pic, kind, secs), t, how) for pic, kind, secs, t, how in items]
        sections.append(f'<h3>{html.escape(title)}</h3><div class="faces">{"".join(cards)}</div>')
    extra = [card(render(n, ev, secs), t, how) for n, ev, secs, t, how in EXTRA]
    everyday = "".join(
        f'<figure class="face small"><img src="guide/{render("e_" + n, "0.05:n" + n, 2.0)}" width="{SIZE}" height="{SIZE}" alt="{NAMES[n]}" loading="lazy"><figcaption><b>{NAMES[n]}</b></figcaption></figure>'
        for n in EVERYDAY)
    rare = "".join(
        f'<figure class="face small"><img src="guide/{render("e_" + n, "0.05:n" + n, 2.0)}" width="{SIZE}" height="{SIZE}" alt="{t}" loading="lazy"><figcaption><b>{t}</b></figcaption></figure>'
        for n, t in RARE)
    with open(os.path.join(ROOT, "tools", "guide.src.html"), encoding="utf-8") as f:
        page = f.read()
    page = (page.replace("<!--FACES-->", "".join(sections)).replace("<!--EXTRA-->", "".join(extra))
            .replace("<!--EVERYDAY-->", everyday).replace("<!--RARE-->", rare))
    with open(os.path.join(ROOT, "docs", "guide.html"), "w", encoding="utf-8", newline="\n") as f:
        f.write(page)
    print("docs/guide.html and", len(os.listdir(OUT)), "pictures")


main()
