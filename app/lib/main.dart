// Bib's app: the link to the keychain. The link itself is native (Android: BibLink, BibService, BibNotifications)
// so it keeps going with the screen closed; this screen picks the keychain, asks for the permissions and shows how
// it is going. Channels: "bib/link" (methods), "bib/events" (status, keychains found, Bib's lines).
import 'dart:async';
import 'dart:convert';
import 'dart:io' show File;
import 'dart:math';

import 'package:flutter/foundation.dart' show mapEquals;
import 'package:flutter/material.dart';
import 'package:flutter/scheduler.dart';
import 'package:flutter/services.dart';

import 'lang.dart';

const _link = MethodChannel('bib/link');
const _events = EventChannel('bib/events');

const _accent = Color(0xFFFF5A1F); // Bib's orange («Приборка»)
const _good = Color(0xFF34C759);

void main() => runApp(const BibApp());

class BibApp extends StatefulWidget {
  const BibApp({super.key});

  @override
  State<BibApp> createState() => _BibAppState();
}

class _BibAppState extends State<BibApp> with WidgetsBindingObserver {
  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
    appTheme.addListener(_restyle);
    appLang.addListener(_restyle);
  }

  String _lang = appLang.value;

  @override
  void dispose() {
    appTheme.removeListener(_restyle);
    appLang.removeListener(_restyle);
    WidgetsBinding.instance.removeObserver(this);
    super.dispose();
  }

  @override
  void didChangePlatformBrightness() => _restyle();

  void _restyle() => setState(() {});

  @override
  Widget build(BuildContext context) {
    final system = WidgetsBinding.instance.platformDispatcher.platformBrightness == Brightness.dark;
    final pal = appTheme.value == 'dark' || (appTheme.value == 'system' && system) ? _darkPal : _lightPal;
    if (!identical(pal, P) || _lang != appLang.value) {
      P = pal;
      _lang = appLang.value;
      // the palette and the words are read while building: every widget is built again with them
      WidgetsBinding.instance.addPostFrameCallback((_) {
        void walk(Element e) {
          e.markNeedsBuild();
          e.visitChildren(walk);
        }

        if (mounted) (context as Element).visitChildren(walk);
      });
    }
    return MaterialApp(title: tr('Bib', 'Bib', 'Биб'), debugShowCheckedModeBanner: false, theme: _theme(pal), home: const HomePage());
  }
}

class HomePage extends StatefulWidget {
  const HomePage({super.key});

  @override
  State<HomePage> createState() => _HomePageState();
}

class _HomePageState extends State<HomePage> {
  Map<String, dynamic> st = {};
  final found = <String, Map<String, dynamic>>{}; // address -> name, rssi
  bool scanning = false;
  bool supported = true; // false where the native side is not there yet (iPhone for now)
  Map<String, dynamic> up = {}; // the firmware update
  Map<String, dynamic> rel = {}; // the newest versions on GitHub
  Map<String, dynamic> gal = {}; // «Галерея»: the photos on Bib, and the ones on their way
  final todo = ValueNotifier<List<Map<String, dynamic>>>([]); // «Заметки»: [{name, items}], also ticked on Bib
  final alarms = ValueNotifier<List<Map<String, dynamic>>>([]); // «Будильник»: Bib's set, also switched on Bib
  final bib = ValueNotifier<Map<String, dynamic>?>(null); // Bib's own settings, null while it has not said
  String? offeredApp; // versions already offered in a window since the app was opened
  String? offeredBib;
  bool asking = false;
  StreamSubscription? sub;
  void Function(void Function())? sheetSet; // the open picker's setState
  final changes = ValueNotifier<int>(0); // the pages opened from here redraw by it

  @override
  void setState(VoidCallback fn) {
    super.setState(fn);
    changes.value++;
  }

  @override
  void initState() {
    super.initState();
    sub = _events.receiveBroadcastStream().listen(_event, onError: (_) => setState(() => supported = false));
    _call('status').then((s) {
      if (s is Map) _status(s);
    });
  }

  void _status(Map<dynamic, dynamic> s) {
    setState(() => st = Map<String, dynamic>.from(s));
    final theme = st['theme'];
    if (theme is String && theme != appTheme.value) appTheme.value = theme;
    final lang = st['lang'];
    if (lang is String) appLang.value = lang;
    final p = st['bib'];
    bib.value = p is Map ? Map<String, dynamic>.from(p) : null;
  }

  @override
  void dispose() {
    sub?.cancel();
    super.dispose();
  }

  /// The app speaks it from now on, and Bib is told (now, and every time it connects).
  void _setLang(String lang) {
    appLang.value = lang;
    setState(() => st['lang'] = lang);
    _call('setLang', {'lang': lang});
    _offerLater(); // a new version waited behind the first question
  }

  Future<dynamic> _call(String m, [Map<String, dynamic>? args]) async {
    try {
      return await _link.invokeMethod(m, args);
    } on MissingPluginException {
      setState(() => supported = false);
    } on PlatformException {
      // nothing to do: the status shows what is wrong
    }
    return null;
  }

  void _event(dynamic e) {
    final m = Map<String, dynamic>.from(e as Map);
    switch (m['type']) {
      case 'status':
        _status(m);
        _offerLater();
      case 'update':
        setState(() => up = m);
        _offerLater();
      case 'list':
        todo.value = _lists(m['lists']);
        setState(() {});
      case 'alarms':
        alarms.value = _alarmList(m['alarms']);
        setState(() {});
      case 'gallery':
        setState(() => gal = m);
      case 'releases':
        setState(() => rel = m);
        _offerLater();
      case 'found':
        found[m['address'] as String] = m;
        sheetSet?.call(() {});
      case 'scanDone':
        scanning = false;
        sheetSet?.call(() {});
    }
  }

  bool get _ready => st['bluetooth'] == true;

  List<Widget> _updateRows(String state) {
    final stage = up['stage'] as String? ?? 'none';
    final busy = stage == 'starting' || stage == 'sending' || stage == 'installing';
    final pct = (up['percent'] as num?)?.toInt() ?? 0;
    final note = up['note'] as String? ?? '';
    final file = up['file'] as String?;
    final onBib = (up['bib'] as String?)?.split(' ').first;
    final newest = rel['firmwareNew'] as String?;
    final loading = rel['firmwareLoading'] == true;
    final offer = newest != null && onBib != null && _newer(newest, onBib);
    final error = rel['error'] as String? ?? '';
    final waits = _appBusy; // installing the app closes it: Bib's update would break half-way
    return [
      Text(tr('On the keychain now: ${up['bib'] ?? '—'}', 'Võtmehoidjal praegu: ${up['bib'] ?? '—'}', 'Сейчас на брелоке: ${up['bib'] ?? '—'}'), style: TextStyle(color: P.sub)),
      if (newest != null)
        Text(onBib != null && !offer ? tr('This is the latest version', 'See on uusim versioon', 'Это последняя версия') : tr('Latest version: $newest', 'Uusim versioon: $newest', 'Последняя версия: $newest'),
            style: TextStyle(color: offer ? P.accentText : P.sub)),
      if (offer) _Notes(_newerNotes(rel['firmwareNotes'], onBib)),
      if (loading) Padding(padding: EdgeInsets.only(top: 8), child: Text(tr('Downloading the firmware…', 'Laadin püsivara alla…', 'Скачиваю прошивку…'))),
      if (error.isNotEmpty) Text(error, style: TextStyle(color: P.accentText)),
      if (waits && !busy) Text(tr('The app updates first.', 'Enne uuendatakse äppi.', 'Сначала обновится приложение.'), style: TextStyle(color: P.sub)),
      if (offer && !busy && !loading)
        Padding(
          padding: const EdgeInsets.only(top: 8),
          child: FilledButton(
              onPressed: state == 'on' && !waits ? () => _call('updateBib') : null, child: Text(tr('Update Bib to $newest', 'Uuenda Bib versioonile $newest', 'Обновить Биба до $newest'))),
        ),
      if (file != null && (busy || note.isNotEmpty)) Text(tr('Installing version: $file', 'Paigaldan versiooni: $file', 'Ставится версия: $file'), style: TextStyle(color: P.faint)),
      if (busy || stage == 'done') ...[
        const SizedBox(height: 10),
        // Bib writes it to flash as it arrives: after the last byte there is only a second of checking
        _step(stage == 'installing' ? tr('Checking on the keychain…', 'Kontrollin võtmehoidjal…', 'Проверка на брелоке…') : tr('Sending and writing to the keychain', 'Saadan ja kirjutan võtmehoidjale', 'Передача и запись на брелок'),
            stage == 'starting' ? null : stage == 'installing' || stage == 'done' ? 100 : pct),
        const SizedBox(height: 6),
        if (busy) Text(tr('Keep the keychain close and don’t close the app.', 'Hoia võtmehoidja lähedal ja ära sulge äppi.', 'Держи брелок рядом и не закрывай приложение.'), style: TextStyle(color: P.faint, fontSize: 12)),
      ],
      if (note.isNotEmpty)
        Padding(
          padding: const EdgeInsets.only(top: 6),
          child: Text(note, style: TextStyle(color: stage == 'done' ? P.good : P.accentText)),
        ),
      Row(children: [
        TextButton(onPressed: busy ? null : () => _call('pickFirmware'), child: Text(tr('From a file', 'Failist', 'Из файла'))),
        TextButton(onPressed: rel['checking'] == true ? null : () => _call('checkReleases'), child: Text(tr('Check', 'Kontrolli', 'Проверить'))),
        const Spacer(),
        if (busy && stage != 'installing') TextButton(onPressed: () => _call('cancelUpdate'), child: Text(tr('Cancel', 'Katkesta', 'Отменить'))),
        if (!busy && file != null && stage != 'done')
          FilledButton(onPressed: state == 'on' && !waits ? () => _call('startUpdate') : null, child: Text(tr('Update', 'Uuenda', 'Обновить'))),
      ]),
    ];
  }

  // the friend far away (BibFar): nothing to type, the two Bibs swap a secret when introduced
  List<Widget> _farRows(String state) {
    final dim = TextStyle(color: P.sub);
    final how = tr('open “Friend” on both Bibs, put them together and tap “Introduce”.', 'ava mõlemal Bibil „Sõber“, pane nad kokku ja vajuta „Tutvusta“.', 'на обоих Бибах открой «Друг», сложи их вместе и нажми «Познакомить».');
    if (st['farReady'] != true) {
      if (state != 'on') return [Text(tr('Appears when Bib is connected.', 'Ilmub, kui Bib on ühendatud.', 'Появится, когда Биб на связи.'), style: dim)];
      if (st['farCapable'] == false) return [Text(tr('Bib needs newer firmware.', 'Bib vajab uuemat püsivara.', 'Нужна новая прошивка Биба.'), style: dim)];
      return [
        Text(
          st['farFriend'] == true
              ? tr('To play from afar too, introduce the Bibs again: first “forget” on both, then $how', 'Et mängida ka kaugelt, tutvusta Bibid uuesti: enne „unusta“ mõlemal, siis $how', 'Чтобы играть и издалека, познакомьте Бибов заново: сначала «забыть» на обоих, потом $how')
              : tr('To share feelings and play even when your friend is not near, introduce the Bibs once: $how', 'Et jagada tundeid ja mängida ka siis, kui sõpra pole lähedal, tutvusta Bibid korra: $how', 'Чтобы обмениваться чувствами и играть, даже когда друга нет рядом, один раз познакомь Бибов: $how'),
          style: TextStyle(color: P.sub, height: 1.4),
        ),
      ];
    }
    final (text, color) = switch (st['farState'] as String? ?? 'off') {
      'peer' => (tr('Friend is online', 'Sõber on võrgus', 'Друг в сети'), P.good),
      'on' => (tr('Connected to the server, no friend yet', 'Serveriga ühendatud, sõpra veel pole', 'На связи с сервером, друга пока нет'), P.sub),
      'connecting' => (tr('Connecting to the server…', 'Ühendan serveriga…', 'Подключаюсь к серверу…'), P.accentText),
      _ => (state == 'on' ? tr('Not connected', 'Pole ühendatud', 'Не подключено') : tr('Starts when the keychain is connected', 'Käivitub, kui võtmehoidja on ühendatud', 'Заработает, когда брелок на связи'), P.sub),
    };
    return [
      Text(text, style: TextStyle(color: color, fontSize: 16)),
      const SizedBox(height: 6),
      Text(tr('When your friend is not near, feelings and games go over the internet.', 'Kui sõpra pole lähedal, liiguvad tunded ja mängud interneti kaudu.', 'Когда друга нет рядом, чувства и игры идут через интернет.'), style: dim),
    ];
  }

  double? nightDrag; // the night's brightness while the finger is on its slider

  List<Widget> _nightRows(String state) {
    final n = (st['night'] as List?)?.map((e) => (e as num).toInt()).toList();
    if (n == null) {
      return [
        _Row(
            icon: 'moon',
            tint: _nightTint,
            title: tr('Night mode', 'Öörežiim', 'Ночной режим'),
            sub: state == 'on' ? tr('Reading the setting from Bib…', 'Loen seadet Bibilt…', 'Читаю настройку с Биба…') : tr('Set it when Bib is connected', 'Saab seada, kui Bib on ühendatud', 'Настраивается, когда Биб на связи')),
      ];
    }
    final sched = n[0] != 0, from = n[1], to = n[2];
    final full = n.length >= 5; // a Bib from before 1.20 knows only the schedule
    final pct = full ? n[3] : 25, now = full && n[4] != 0;
    String hh(int h) => '${h.toString().padLeft(2, '0')}:00';
    Future<void> set(bool sched, int from, int to, [int? pct]) async {
      final s = await _call('night', {'on': sched, 'from': from, 'to': to, 'pct': ?pct});
      if (s is Map) setState(() => st = Map<String, dynamic>.from(s));
    }

    Future<void> switchNow(bool on) async {
      final s = await _call('nightNow', {'on': on});
      if (s is Map) setState(() => st = Map<String, dynamic>.from(s));
    }

    Widget hour(int value, void Function(int) pick) => DropdownButton<int>(
          value: value,
          menuMaxHeight: 320,
          underline: const SizedBox(),
          borderRadius: BorderRadius.circular(14),
          style: TextStyle(fontSize: 16, fontWeight: FontWeight.w600, color: P.text),
          items: [
            for (var h = 0; h < 24; h++) DropdownMenuItem(value: h, child: Text(hh(h))),
          ],
          onChanged: (h) => h == null ? null : pick(h),
        );

    final hours = Padding(
      padding: const EdgeInsets.fromLTRB(16, 0, 16, 8),
      child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        Container(
          width: double.infinity,
          padding: const EdgeInsets.only(left: 50),
          child: Wrap(spacing: 18, children: [ // with large letters the second goes under the first
            for (final (word, value, pick) in [
              (tr('from', 'alates', 'с'), from, (int h) => set(sched, h, to)),
              (tr('to', 'kuni', 'до'), to, (int h) => set(sched, from, h)),
            ])
              Row(mainAxisSize: MainAxisSize.min, children: [
                Text(word, style: TextStyle(fontSize: 16, color: P.sub)),
                const SizedBox(width: 10),
                hour(value, pick),
              ]),
          ]),
        ),
        if (from == to)
          Padding(
            padding: const EdgeInsets.only(left: 50, bottom: 4),
            child: Text(tr('Start and end are the same: the schedule won’t switch it on.', 'Algus ja lõpp langevad kokku: ajakava järgi see sisse ei lülitu.', 'Начало и конец совпадают: по расписанию не включится.'), style: TextStyle(color: P.accentText, fontSize: 12)),
          ),
      ]),
    );

    if (!full) { // the older Bib: its one switch is the schedule
      return [
        _Row(
          icon: 'moon',
          tint: _nightTint,
          title: tr('Night mode', 'Öörežiim', 'Ночной режим'),
          sub: tr('Dim screen, no sounds; notifications wait till morning. Update Bib to switch it on by hand and set the brightness', 'Hämar ekraan, helideta; teavitused ootavad hommikut. Uuenda Bibi, et lülitada seda käsitsi ja seada heledust', 'Экран тусклый, без звуков; уведомления ждут утра. Обнови Биба: появятся включение вручную и яркость'),
          onTap: () => set(!sched, from, to),
          trailing: _toggle(sched, (v) => set(v, from, to)),
        ),
        hours,
      ];
    }

    final shown = nightDrag ?? pct.toDouble().clamp(5, 100);
    return [
      _Row(
        icon: 'moon',
        tint: _nightTint,
        title: tr('Night mode', 'Öörežiim', 'Ночной режим'),
        sub: switch ((now, sched && from != to)) {
          (true, true) => tr('On until ${hh(to)}', 'Sees kuni ${hh(to)}', 'Включён до ${hh(to)}'),
          (true, false) => tr('On until you switch it off', 'Sees, kuni lülitad välja', 'Включён, пока не выключишь'),
          (false, true) => tr('Switches on at ${hh(from)}', 'Lülitub sisse kell ${hh(from)}', 'Включится в ${hh(from)}'),
          (false, false) => tr('Dim screen, no sounds; notifications wait till morning', 'Hämar ekraan, helideta; teavitused ootavad hommikut', 'Экран тусклый, без звуков; уведомления ждут утра'),
        },
        onTap: () => switchNow(!now),
        trailing: _toggle(now, switchNow),
      ),
      _Row(
        icon: 'clock',
        tint: _nightTint,
        title: tr('On a schedule', 'Ajakava järgi', 'По расписанию'),
        sub: sched ? tr('Switches on and off by itself every day', 'Lülitub iga päev ise sisse ja välja', 'Каждый день сам включится и выключится') : tr('Off: by hand only', 'Väljas: ainult käsitsi', 'Выключено: только вручную'),
        onTap: () => set(!sched, from, to),
        trailing: _toggle(sched, (v) => set(v, from, to)),
      ),
      if (sched) hours,
      Column(children: [
        _Row(
          icon: 'sun',
          tint: _nightTint,
          title: tr('Brightness at night', 'Heledus öösel', 'Яркость ночью'),
          sub: tr('The screen is no brighter than this at night', 'Öösel pole ekraan sellest heledam', 'Экран не ярче этого, пока ночь'),
          trailing: Text('${shown.round()}%', style: TextStyle(fontSize: 15, fontWeight: FontWeight.w600, color: P.sub)),
        ),
        Padding(
          padding: const EdgeInsets.fromLTRB(42, 0, 2, 6),
          child: Semantics(label: tr('Brightness at night', 'Heledus öösel', 'Яркость ночью'), child: Slider(
            value: shown.toDouble(),
            min: 5,
            max: 100,
            divisions: 19,
            onChanged: (v) => setState(() => nightDrag = v),
            onChangeEnd: (v) async {
              await set(sched, from, to, v.round());
              if (mounted) setState(() => nightDrag = null);
            },
          )),
        ),
      ]),
    ];
  }

  String? get _onBib => (up['bib'] as String?)?.split(' ').first;
  bool get _appBusy => (rel['appStage'] as String? ?? 'none') != 'none';
  bool get _bibHasNew {
    final newest = rel['firmwareNew'] as String?, have = _onBib;
    return newest != null && have != null && _newer(newest, have);
  }
  bool get _bibBusy => const ['starting', 'sending', 'installing'].contains(up['stage']) || rel['firmwareLoading'] == true;
  bool get _bibUpdateOnTop => _bibBusy || (up['stage'] == 'done' && up['bib'] == null); // until it is back

  /// The lines of every version newer than the one here.
  static List<String> _newerNotes(dynamic notes, String? have) => [
        if (notes is List)
          for (final e in notes)
            if (have == null || _newer((e as Map)['version'] as String, have))
              for (final line in (e as Map)['new'] as List) line as String,
      ];

  void _offerLater() => WidgetsBinding.instance.addPostFrameCallback((_) => _offer());

  /// The app's update, from wherever it was asked: back to the home screen, where its progress shows.
  void _updateApp() {
    Navigator.of(context).popUntil((r) => r.isFirst);
    if (homeScroll.hasClients) homeScroll.jumpTo(0);
    _call('updateApp');
  }

  /// A new version of the app, or of Bib's firmware: a window as soon as it is known, once; "Позже" skips it. With
  /// both, the app goes first, and the new app asks about Bib's.
  Future<void> _offer() async {
    if (asking || !mounted || st['lang'] == null) return; // not over the choice of language
    final app = rel['appNew'] as String?;
    if (app != null && offeredApp != app && !_appBusy && !_bibBusy) {
      offeredApp = app;
      final then = _bibHasNew;
      final go = await _ask(tr('New app version $app', 'Äpi uus versioon $app', 'Новая версия приложения $app'), [
        ..._newerNotes(rel['appNotes'], rel['appVersion'] as String?),
        if (then) tr('${st['name'] ?? 'Bib'} has an update too: open the app again and I’ll ask about it.', 'Ka Bibile (${st['name'] ?? 'Bib'}) on uuendus: ava äpp uuesti ja ma küsin selle kohta.', 'Для ${st['name'] ?? 'Биба'} тоже есть обновление: открой приложение снова, и я спрошу.'),
      ]);
      if (go) {
        _updateApp(); // the app restarts: nothing else to offer now
      } else {
        _offerLater();
      }
      return;
    }
    if (_appBusy) return; // Bib waits for the app
    final newest = rel['firmwareNew'] as String?;
    final have = _onBib;
    final name = st['name'] as String? ?? tr('Bib', 'Bib', 'Биба');
    if (st['state'] == 'on' && newest != null && have != null && !_bibBusy && _newer(newest, have) && offeredBib != '$name $newest') {
      offeredBib = '$name $newest';
      final go = await _ask(tr('New firmware for $name: $newest', 'Uus püsivara ($name): $newest', 'Новая прошивка для $name: $newest'), _newerNotes(rel['firmwareNotes'], have));
      if (go) _call('updateBib');
    }
  }

  Future<bool> _ask(String title, List<String> notes) async {
    asking = true;
    final go = await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: Text(title, style: const TextStyle(fontSize: 20)),
        content: SingleChildScrollView(child: _Notes(notes)),
        actions: [
          TextButton(onPressed: () => Navigator.pop(ctx, false), child: Text(tr('Later', 'Hiljem', 'Позже'))),
          FilledButton(onPressed: () => Navigator.pop(ctx, true), child: Text(tr('Update', 'Uuenda', 'Обновить'))),
        ],
      ),
    );
    asking = false;
    return go == true;
  }

  static bool _newer(String a, String b) {
    List<int> parts(String v) => [for (final p in v.split('.')) int.tryParse(p) ?? 0, 0, 0, 0];
    final x = parts(a), y = parts(b);
    for (var i = 0; i < 3; i++) {
      if (x[i] != y[i]) return x[i] > y[i];
    }
    return false;
  }

  /// A newer app on GitHub: at the top of the screen until installed.
  Widget _appUpdate() {
    final stage = rel['appStage'] as String? ?? 'none';
    final note = rel['appNote'] as String? ?? '';
    return _Section(title: tr('New app version', 'Äpi uus versioon', 'Новая версия приложения'), children: [
      Text(tr('${rel['appNew']} is out, you have ${rel['appVersion']}.', 'Saadaval on ${rel['appNew']}, sinul on ${rel['appVersion']}.', 'Доступна ${rel['appNew']}, у тебя ${rel['appVersion']}.')),
      if (stage == 'none') _Notes(_newerNotes(rel['appNotes'], rel['appVersion'] as String?)), // under way: the progress is what matters
      const SizedBox(height: 8),
      if (stage == 'loading') _step(tr('Downloading', 'Laadin alla', 'Скачиваю'), (rel['appPercent'] as num?)?.toInt() ?? 0),
      if (stage == 'installing') Text(tr('Confirm the install in Android’s window.', 'Kinnita paigaldus Androidi aknas.', 'Подтверди установку в окне Android.'), style: TextStyle(color: P.sub)),
      if (note.isNotEmpty) Text(note, style: TextStyle(color: P.accentText)),
      if (stage != 'loading')
        Align(
          alignment: Alignment.centerRight,
          child: FilledButton(
              onPressed: _bibBusy ? null : _updateApp,
              child: Text(_bibBusy ? tr('Bib’s update finishes first', 'Enne lõpeb Bibi uuendus', 'Сначала закончится обновление Биба') : tr('Update the app', 'Uuenda äppi', 'Обновить приложение'))),
        ),
    ]);
  }

  /// One step of the update: its name, the exact percentage, a bar (null: not started yet, still connecting).
  Widget _step(String name, int? pct) => Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
        Row(children: [
          Expanded(child: Text(name, style: TextStyle(color: P.sub))),
          Text('${pct ?? 0}%', style: const TextStyle(fontFeatures: [FontFeature.tabularFigures()])),
        ]),
        const SizedBox(height: 4),
        LinearProgressIndicator(value: pct == null ? null : pct / 100, color: (pct ?? 0) >= 100 ? _good : null),
      ]);

  String _townLine(Map<String, dynamic> c) {
    final at = (c['at'] as num?)?.toInt() ?? 0;
    final text = c['text'] as String? ?? '';
    if (at == 0 || text.isEmpty) return tr('loading…', 'laadin…', 'загружается…');
    final d = DateTime.fromMillisecondsSinceEpoch(at);
    String two(int v) => v.toString().padLeft(2, '0');
    return '$text  ·  ${two(d.hour)}:${two(d.minute)}';
  }

  Future<void> _weather(String method, [Map<String, dynamic>? args]) async {
    final s = await _call(method, args);
    if (s is Map) setState(() => st = Map<String, dynamic>.from(s));
  }

  Future<void> _pickCity() async {
    final city = await showDialog<Map<String, dynamic>>(context: context, builder: (_) => _CityDialog(search: (q) => _call('citySearch', {'query': q})));
    if (city == null) return;
    await _weather('addCity', {'name': city['name'], 'lat': city['lat'], 'lon': city['lon'], 'id': city['id']});
  }

  /// A town dragged to another place; the first is the main one.
  void _moveTown(int from, int to) {
    final list = List.of(st['cities'] as List);
    list.insert(to, list.removeAt(from));
    setState(() {
      st['cities'] = list; // at once, or the row jumps back until the phone side answers
      wxShown = 0; // the card shows the main one
    });
    _weather('cityMove', {'from': from, 'to': to});
  }

  List<Widget> _weatherRows() {
    final cities = [for (final c in (st['cities'] as List?) ?? const []) Map<String, dynamic>.from(c as Map)];
    final error = st['weatherError'] as String?;
    return [
      if (cities.isEmpty) Text(tr('Pick a town and Bib will show the weather.', 'Vali linn ja Bib näitab ilma.', 'Выбери город, и Биб покажет погоду.'), style: TextStyle(color: P.sub)),
      if (cities.isNotEmpty)
        ReorderableListView(
          shrinkWrap: true,
          physics: const NeverScrollableScrollPhysics(),
          buildDefaultDragHandles: false,
          onReorderItem: _moveTown,
          proxyDecorator: (child, index, animation) => Material(color: P.card, elevation: 6, borderRadius: BorderRadius.circular(14), child: child),
          children: [
            for (final (i, c) in cities.indexed)
              Row(key: ValueKey(c['key']), children: [
                if (cities.length > 1)
                  ReorderableDragStartListener(
                    index: i,
                    child: SizedBox.square(dimension: 44, child: Center(child: Ico('drag', size: 20, color: P.faint))),
                  ),
                Expanded(
                  child: Padding(
                    padding: const EdgeInsets.symmetric(vertical: 4),
                    child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                      Text(c['name'] as String, style: const TextStyle(fontSize: 16)),
                      Text(_townLine(c), style: TextStyle(color: P.sub, fontSize: 13)),
                    ]),
                  ),
                ),
                IconButton(tooltip: tr('Remove', 'Eemalda', 'Убрать'), icon: Ico('close', size: 20, color: P.sub), onPressed: () => _weather('removeCity', {'index': i})),
              ]),
          ],
        ),
      if (error != null) Text(error, style: TextStyle(color: P.accentText, fontSize: 13)),
      Row(children: [
        if (cities.length < 3) TextButton(onPressed: _pickCity, child: Text(tr('Add a town', 'Lisa linn', 'Добавить город'))),
        const Spacer(),
        if (cities.isNotEmpty) IconButton(tooltip: tr('Refresh', 'Värskenda', 'Обновить'), icon: Ico('refresh', color: P.sub), onPressed: () => _weather('weatherRefresh')),
      ]),
      Text(tr('Forecast: Open-Meteo.com (CC BY 4.0). Only the coordinates of the chosen towns are sent.', 'Prognoos: Open-Meteo.com (CC BY 4.0). Saadetakse ainult valitud linnade koordinaadid.', 'Прогноз: Open-Meteo.com (CC BY 4.0). Отправляются только координаты выбранных городов.'),
          style: TextStyle(color: P.faint, fontSize: 11)),
    ];
  }

  Future<void> _pick() async {
    if (!_ready) {
      await _call('permissions');
      return;
    }
    found.clear();
    scanning = true;
    await _call('scan');
    if (!mounted) return;
    await showModalBottomSheet(
      context: context,
      showDragHandle: true,
      builder: (ctx) => StatefulBuilder(builder: (ctx, set) {
        sheetSet = set;
        final list = found.values.toList()..sort((a, b) => (b['rssi'] as int).compareTo(a['rssi'] as int));
        return SafeArea(
          child: Padding(
            padding: const EdgeInsets.fromLTRB(20, 0, 20, 20),
            child: Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.start, children: [
              Row(children: [
                Text(tr('Keychains nearby', 'Läheduses olevad võtmehoidjad', 'Брелоки рядом'), style: TextStyle(fontSize: 20, fontWeight: FontWeight.w600)),
                const Spacer(),
                if (scanning) const SizedBox(width: 18, height: 18, child: CircularProgressIndicator(strokeWidth: 2)),
              ]),
              const SizedBox(height: 6),
              Text(tr('Bib goes by the name it was given (Boba, Biba…) or “Bib”.', 'Bib kannab talle antud nime (Boba, Biba…) või „Bib“.', 'Биб называется так, как его назвали (Boba, Biba…) или «Bib».'),
                  style: TextStyle(color: P.sub)),
              const SizedBox(height: 12),
              if (list.isEmpty && !scanning) Text(tr('Nobody found. Is the keychain close, awake, and its Bluetooth on?', 'Kedagi ei leitud. Kas võtmehoidja on lähedal, ärkvel ja selle Bluetooth sees?', 'Никого не нашлось. Брелок рядом, не спит, и Bluetooth на нём включён?')),
              ConstrainedBox(
                constraints: const BoxConstraints(maxHeight: 360),
                child: ListView(shrinkWrap: true, children: [
                  for (final d in list)
                    ListTile(
                      contentPadding: EdgeInsets.zero,
                      leading: const _MiniFace(36),
                      title: Text(d['name'] as String),
                      subtitle: Text(tr('${d['address']} · ${d['rssi']} dBm', '${d['address']} · ${d['rssi']} dBm', '${d['address']} · ${d['rssi']} дБм'), style: TextStyle(color: P.faint)),
                      onTap: () async {
                        Navigator.pop(ctx);
                        final s = await _call('choose', {'address': d['address'], 'name': d['name']});
                        if (s is Map) _status(s);
                      },
                    ),
                ]),
              ),
              if (st['name'] != null)
                TextButton(
                  onPressed: () {
                    Navigator.pop(ctx);
                    _forget();
                  },
                  child: Text(tr('Forget ${st['name']}', 'Unusta ${st['name']}', 'Забыть ${st['name']}')),
                ),
            ]),
          ),
        );
      }),
    );
    sheetSet = null;
    _call('stopScan');
  }

  Future<void> _forget() async {
    final name = st['name'];
    final yes = await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: Text(tr('Forget $name?', 'Unustada $name?', 'Забыть $name?')),
        content: Text(tr('The app will stop talking to it. To remove the pairing too, also forget the keychain in the phone’s Bluetooth settings.', 'Äpp ei võta temaga enam ühendust. Sidumise eemaldamiseks unusta võtmehoidja ka telefoni Bluetoothi seadetes.', 'Приложение перестанет с ним связываться. Чтобы убрать и пару, забудь брелок ещё и в настройках '
            'Bluetooth телефона.')),
        actions: [
          TextButton(onPressed: () => Navigator.pop(ctx, false), child: Text(tr('Cancel', 'Loobu', 'Отмена'))),
          FilledButton(onPressed: () => Navigator.pop(ctx, true), child: Text(tr('Forget', 'Unusta', 'Забыть'))),
        ],
      ),
    );
    if (yes != true) return;
    final s = await _call('forget');
    if (s is Map) _status(s);
  }

  // ---------- the home screen: Bib on top, then the weather and the lists; everything else is in the settings ----------

  String _state() => st['state'] as String? ?? 'off';
  bool get _linked => _state() == 'on';
  int get _pct => (st['bibBattery'] as num?)?.toInt() ?? -1;
  final homeScroll = ScrollController();
  int wxShown = 0; // the town on the weather card

  /// What Bib says about himself, by how things stand.
  String _says(String state) {
    if (st['name'] == null) return tr('Hi! Let’s find your Bib.', 'Tere! Otsime su Bibi üles.', 'Привет! Давай найдём твоего Биба.');
    return switch (state) {
      'on' => st['bibCharging'] == true
          ? tr('Mmm, charging!', 'Mmm, laadimine!', 'Ммм, зарядка!')
          : (_pct >= 0 && _pct <= 20)
              ? tr('I could use a charge…', 'Võiksin laadida…', 'Мне бы подзарядиться…')
              : tr('I’m connected!', 'Olen ühenduses!', 'Я на связи!'),
      'connecting' => tr('Looking for you…', 'Otsin sind…', 'Ищу тебя…'),
      'pairing' => tr('Check the code and we’re friends.', 'Võrdle koodi ja saame sõpradeks.', 'Сверь код, и подружимся.'),
      'pairfail' => tr('We couldn’t pair.', 'Sõbraks saamine ei õnnestunud.', 'Подружиться не вышло.'),
      'old' => tr('I need new firmware.', 'Mul on uut püsivara vaja.', 'Мне нужна новая прошивка.'),
      _ => tr('I can’t see you. Am I close?', 'Ma ei näe sind. Kas olen lähedal?', 'Не вижу тебя. Я рядом?'),
    };
  }

  /// The permissions and switches: all of them for the settings, or only what is still missing.
  List<Widget> _needs({bool all = false}) => [
        for (final (done, title, note, action, tap) in [
          (st['bluetooth'] == true && st['notify'] == true, 'Bluetooth', tr('Find Bib and stay connected', 'Bibi leidmiseks ja ühenduses püsimiseks', 'Найти Биба и держать связь'), tr('Allow', 'Luba', 'Разрешить'), () => _call('permissions')),
          (st['access'] == true, tr('Notification access', 'Juurdepääs teavitustele', 'Доступ к уведомлениям'), tr('Show the phone’s notifications on Bib', 'Näita telefoni teavitusi Bibil', 'Показывать уведомления телефона на Бибе'), tr('Open', 'Ava', 'Открыть'), () => _call('notificationAccess')),
          (st['mic'] == true, tr('Speech recognition', 'Kõnetuvastus', 'Распознавание речи'), tr('Understand what you say to Bib', 'Et aru saada, mida Bibile ütled', 'Понимать, что ты говоришь Бибу'), tr('Allow', 'Luba', 'Разрешить'), () => _call('micPermission')),
          (st['battery'] == true, tr('Work in the background', 'Töötamine taustal', 'Работа в фоне'), tr('So the link holds while the app is closed', 'Et ühendus püsiks ka suletud äpiga', 'Чтобы связь не рвалась, когда приложение закрыто'), tr('Allow', 'Luba', 'Разрешить'), () => _call('battery')),
        ])
          if (all || !done) _Need(done: done, title: title, note: note, action: action, onTap: tap),
      ];

  int get _missing => _needs().length + (_linked && st['input'] == 0 ? 1 : 0);

  Widget _hero(String? name, String state) {
    final finding = st['bibFinding'] == true;
    final friend = st['friendName'] as String? ?? '';
    return Column(children: [
      const SizedBox(height: 4),
      Container(
        width: 168,
        height: 168,
        decoration: BoxDecoration(shape: BoxShape.circle, boxShadow: [
          if (!P.dark) const BoxShadow(color: Colors.white, spreadRadius: 6),
          BoxShadow(color: _accent.withAlpha(P.dark ? 72 : 56), blurRadius: 64, offset: const Offset(0, 22)),
        ]),
        child: _Eyes(on: state == 'on', size: 168),
      ),
      const SizedBox(height: 14),
      Text(name ?? tr('Bib', 'Bib', 'Биб'), style: TextStyle(fontSize: 30, fontWeight: FontWeight.w700, letterSpacing: -0.5, color: P.text)),
      const SizedBox(height: 8),
      Container(
        padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 7),
        decoration: BoxDecoration(
          color: P.dark ? P.chip : P.card,
          border: P.dark ? null : Border.all(color: P.line),
          borderRadius: const BorderRadius.only(
              topLeft: Radius.circular(16), topRight: Radius.circular(16), bottomRight: Radius.circular(16), bottomLeft: Radius.circular(4)),
        ),
        child: Text(_says(state), style: TextStyle(fontSize: 15, color: P.text)),
      ),
      if (state == 'on')
        Padding(
          padding: const EdgeInsets.only(top: 2),
          child: Wrap(alignment: WrapAlignment.center, spacing: 8, children: [
            if (_pct >= 0)
              _Chip(label: tr('Bib’s battery', 'Bibi aku', 'Батарея Биба'), onTap: () => _push(_BatteryPage(host: this)), children: [_Battery(percent: _pct, charging: st['bibCharging'] == true)]),
            if (friend.isNotEmpty && st['farState'] == 'peer')
              _Chip(onTap: _openFriend, children: [
                Container(width: 7, height: 7, decoration: BoxDecoration(color: P.good, shape: BoxShape.circle)),
                const SizedBox(width: 6),
                Text(tr('$friend is online', '$friend on võrgus', '$friend в сети'), style: TextStyle(fontSize: 13, color: P.sub)),
              ]),
          ]),
        ),
      SizedBox(height: state == 'on' ? 8 : 16),
      if (name == null)
        _Pill(label: tr('Find Bib', 'Leia Bib', 'Найти Биба'), icon: 'search', onTap: _pick)
      else
        Row(children: [
          Expanded(
            flex: 3,
            child: _Pill(
              label: finding ? tr('Stop ringing', 'Lõpeta helisemine', 'Хватит звенеть') : tr('Where are you, $name?', 'Kus sa oled, $name?', 'Где ты, $name?'),
              icon: finding ? 'stop' : 'sound',
              onTap: state == 'on'
                  ? () async {
                      final s = await _call('findBib', {'on': !finding});
                      if (s is Map) setState(() => st = Map<String, dynamic>.from(s));
                    }
                  : null,
            ),
          ),
          const SizedBox(width: 10),
          Expanded(
            flex: 2,
            child: _GhostPill(
              label: tr('Stats', 'Näitajad', 'Состояние'),
              onTap: state == 'on' ? () => _push(_StatsPage(host: this)) : null,
            ),
          ),
        ]),
    ]);
  }

  Widget _cityChip(String name, bool on, VoidCallback tap) => Padding(
        padding: const EdgeInsets.only(right: 6),
        child: _Roomy(
          selected: on,
          onTap: tap,
          child: Material(
          color: on ? (P.dark ? const Color(0x24FFFFFF) : Colors.white) : Colors.transparent,
          elevation: on && !P.dark ? 1 : 0,
          shape: const StadiumBorder(),
          child: InkWell(
            customBorder: const StadiumBorder(),
            onTap: tap,
            child: Container(
              height: 32,
              padding: const EdgeInsets.symmetric(horizontal: 12),
              alignment: Alignment.center,
              child: Text(name, style: TextStyle(fontSize: 14, fontWeight: on ? FontWeight.w500 : FontWeight.w400, color: on ? P.wxText : P.wxSub)),
            ),
          ),
          ),
        ),
      );

  Widget _weatherCard() {
    final cities = [for (final c in (st['cities'] as List?) ?? const []) Map<String, dynamic>.from(c as Map)];
    final box = BoxDecoration(
      borderRadius: BorderRadius.circular(24),
      border: Border.all(color: P.line),
      gradient: LinearGradient(begin: Alignment.topLeft, end: Alignment.bottomRight, colors: P.wx),
    );
    if (cities.isEmpty) {
      return Container(
        decoration: box,
        padding: const EdgeInsets.all(18),
        child: Row(children: [
          _WxIcon(2, size: 44, color: P.wxSub),
          const SizedBox(width: 14),
          Expanded(child: Text(tr('Pick a town and Bib will show the weather', 'Vali linn ja Bib näitab ilma', 'Выбери город, и Биб покажет погоду'), style: TextStyle(fontSize: 15, color: P.wxText))),
          TextButton(onPressed: _pickCity, child: Text(tr('Choose', 'Vali', 'Выбрать'))),
        ]),
      );
    }
    if (wxShown >= cities.length) wxShown = 0;
    final c = cities[wxShown];
    final w = (c['line'] as String? ?? '').split(' ');
    int n(int i) => i < w.length ? int.tryParse(w[i]) ?? 0 : 0;
    final ready = w.length > 12;
    String later = '—'; // three hours on
    if (ready) {
      final hours = w[11].split(';');
      if (hours.length > 2) {
        final h = hours[2].split(',');
        if (h.length == 3) later = '${_deg(int.tryParse(h[1]) ?? 0)}°';
      }
    }
    final at = (c['at'] as num?)?.toInt() ?? 0;
    String two(int v) => v.toString().padLeft(2, '0');
    final when = at == 0 ? '' : '${two(DateTime.fromMillisecondsSinceEpoch(at).hour)}:${two(DateTime.fromMillisecondsSinceEpoch(at).minute)}';
    Widget cell(String label, String value) => Expanded(
          child: Container(
            padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 10),
            decoration: BoxDecoration(color: P.wxCell, borderRadius: BorderRadius.circular(14)),
            child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
              Text(label, style: TextStyle(fontSize: 12, color: P.wxSub)),
              const SizedBox(height: 2),
              Text(value, style: TextStyle(fontSize: 17, fontWeight: FontWeight.w600, color: P.wxText)),
            ]),
          ),
        );
    return Container(
      decoration: box,
      child: Material(
        type: MaterialType.transparency,
        child: InkWell(
        borderRadius: BorderRadius.circular(24),
        onTap: _openWeather,
        child: Padding(
        padding: const EdgeInsets.fromLTRB(18, 10, 18, 18),
        child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
          Row(children: [
            Expanded(
              child: SingleChildScrollView(
                scrollDirection: Axis.horizontal,
                child: Row(children: [
                  for (final (i, t) in cities.indexed) _cityChip(t['name'] as String, i == wxShown, () => setState(() => wxShown = i)),
                  if (cities.length < 3)
                    _Roomy(
                      label: tr('Add a town', 'Lisa linn', 'Добавить город'),
                      onTap: _pickCity,
                      child: Material(
                        color: Colors.transparent,
                        shape: CircleBorder(side: BorderSide(color: P.wxSub.withAlpha(110))),
                        child: InkWell(
                            customBorder: const CircleBorder(),
                            onTap: _pickCity,
                            child: SizedBox.square(dimension: 32, child: Center(child: Ico('plus', size: 16, color: P.wxSub)))),
                      ),
                    ),
                ]),
              ),
            ),
            if (when.isNotEmpty) Text(when, style: TextStyle(fontSize: 12, color: P.wxSub)),
          ]),
          const SizedBox(height: 6),
          if (!ready)
            Text(tr('Loading the forecast…', 'Laadin prognoosi…', 'Загружаю прогноз…'), style: TextStyle(fontSize: 15, color: P.wxSub))
          else ...[
            Row(children: [
              Expanded(
                child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                  Text('${_deg(n(1))}°',
                      style: TextStyle(fontSize: 54, fontWeight: FontWeight.w600, letterSpacing: -2, height: 1, color: P.wxText)),
                  const SizedBox(height: 6),
                  Text(_wxWord(n(2)), style: TextStyle(fontSize: 15, color: P.wxSub)),
                ]),
              ),
              _WxIcon(n(2), size: 60, color: P.wxSub),
            ]),
            const SizedBox(height: 14),
            Row(children: [
              cell(tr('In 3 h', '3 t pärast', 'Через 3 ч'), later),
              const SizedBox(width: 8),
              cell(tr('Today', 'Täna', 'Сегодня'), '${_deg(n(3))}…${_deg(n(4))}°'),
              const SizedBox(width: 8),
              cell(tr('Tomorrow', 'Homme', 'Завтра'), '${_deg(n(7))}…${_deg(n(8))}°'),
            ]),
          ],
        ]),
        ),
        ),
      ),
    );
  }

  /// The notes: the first five, each its name and how it starts; a tap opens it.
  Widget _listCard() {
    final notes = todo.value;
    final shown = notes.take(5).toList();
    return Container(
      padding: const EdgeInsets.fromLTRB(18, 10, 8, 12),
      decoration: BoxDecoration(
        color: P.card,
        borderRadius: BorderRadius.circular(24),
        border: Border.all(color: P.line),
        gradient: P.dark ? const LinearGradient(begin: Alignment.topCenter, end: Alignment.bottomCenter, colors: [Color(0xFF18181C), Color(0xFF141416)]) : null,
      ),
      child: Material(type: MaterialType.transparency, child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        Row(children: [
          Expanded(child: Text(tr('Notes', 'Märkmed', 'Заметки'), style: TextStyle(fontSize: 16, fontWeight: FontWeight.w600, color: P.text))),
          if (notes.isNotEmpty && notes.length < 30)
            IconButton(tooltip: tr('New note', 'Uus märge', 'Новая заметка'), icon: const Ico('plus', size: 20), onPressed: () => _newNote(context, _call, todo)),
        ]),
        if (notes.isEmpty)
          Padding(
            padding: const EdgeInsets.fromLTRB(0, 2, 10, 4),
            child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
              Text(tr('No notes yet. Write to-dos, shopping or answers here, read and tick them on Bib.', 'Märkmeid veel pole. Kirjuta siia tegemised, ostud või vastused, loe ja märgi neid Bibil.', 'Заметок пока нет. Пиши здесь дела, покупки или ответы, читай и отмечай их на Бибе.'),
                  style: TextStyle(fontSize: 15, color: P.sub)),
              const SizedBox(height: 10),
              FilledButton.icon(
                  onPressed: () => _newNote(context, _call, todo),
                  icon: const Ico('plus', size: 18, color: _onAccent),
                  label: Text(tr('Add the first note', 'Lisa esimene märge', 'Добавить первую заметку'))),
            ]),
          ),
        for (final (i, n) in shown.indexed)
          InkWell(
            borderRadius: BorderRadius.circular(12),
            onTap: () => _openNote(context, _call, todo, i),
            child: Container(
              width: double.infinity,
              padding: const EdgeInsets.fromLTRB(0, 10, 10, 10),
              decoration: BoxDecoration(border: i < shown.length - 1 ? Border(bottom: BorderSide(color: P.line)) : null),
              child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                Text(_noteTitle(n), maxLines: 1, overflow: TextOverflow.ellipsis, style: TextStyle(fontSize: 16, fontWeight: FontWeight.w600, color: P.text)),
                const SizedBox(height: 2),
                Text(_notePreview(n['items'] as List<Map<String, dynamic>>),
                    maxLines: 1, overflow: TextOverflow.ellipsis, style: TextStyle(fontSize: 14, color: P.sub)),
              ]),
            ),
          ),
        if (notes.length > shown.length)
          TextButton(
              onPressed: () => _push(_NotesPage(call: _call, items: todo)),
              child: Text(tr('All notes (${notes.length})', 'Kõik märkmed (${notes.length})', 'Все заметки (${notes.length})'))),
      ])),
    );
  }

  Future<void> _alarmsSave(List<Map<String, dynamic>> list) async {
    setState(() => alarms.value = list); // at once; Bib's answer follows
    final r = await _call('alarmsSave', {'alarms': list});
    if (r is List) setState(() => alarms.value = _alarmList(r));
  }

  Widget _alarmCard() {
    final list = alarms.value;
    final next = _nextRing(list);
    void edit(int i) => _push(_AlarmPage(call: _call, alarms: alarms, index: i, linked: _linked));
    return Container(
      padding: const EdgeInsets.fromLTRB(18, 14, 10, 8),
      decoration: BoxDecoration(
        color: P.card,
        borderRadius: BorderRadius.circular(24),
        border: Border.all(color: P.line),
        gradient: P.dark ? const LinearGradient(begin: Alignment.topCenter, end: Alignment.bottomCenter, colors: [Color(0xFF18181C), Color(0xFF141416)]) : null,
      ),
      child: Material(type: MaterialType.transparency, child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        Row(children: [
          Expanded(
            child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
              Text(tr('Alarms', 'Äratused', 'Будильники'), style: TextStyle(fontSize: 16, fontWeight: FontWeight.w600, color: P.text)),
              const SizedBox(height: 2),
              Text(
                  next != null
                      ? tr('Next ${_inText(next)}', 'Järgmine ${_inText(next)}', 'Следующий ${_inText(next)}')
                      : list.isEmpty
                          ? tr('Bib wakes you and won’t just give up', 'Bib äratab ega jäta niisama järele', 'Биб разбудит и просто так не отстанет')
                          : tr('All off', 'Kõik väljas', 'Все выключены'),
                  style: TextStyle(fontSize: 13, color: P.sub)),
            ]),
          ),
          if (list.length < _alarmMax) TextButton(onPressed: () => edit(-1), child: Text(tr('Add', 'Lisa', 'Добавить'))),
        ]),
        const SizedBox(height: 6),
        for (final (i, a) in list.indexed)
          InkWell(
            onTap: () => edit(i),
            child: Container(
              constraints: const BoxConstraints(minHeight: 60),
              padding: const EdgeInsets.only(right: 4),
              decoration: BoxDecoration(border: Border(top: BorderSide(color: P.line))),
              child: Row(children: [
                Expanded(
                  child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                    Text(_hm(a),
                        style: TextStyle(
                            fontSize: 26, fontWeight: FontWeight.w600, letterSpacing: -0.5, color: a['on'] == true ? P.text : P.faint)),
                    Text(
                        [
                          if ((a['name'] as String? ?? '').isNotEmpty) a['name'] as String,
                          _daysText(a['days'] as int),
                          _howShort[a['how'] as int],
                        ].join(' · '),
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: TextStyle(fontSize: 13, color: P.sub)),
                  ]),
                ),
                Semantics(
                  label: _hm(a),
                  child: Switch(value: a['on'] == true, onChanged: (v) => _alarmsSave([for (final (k, b) in list.indexed) k == i ? {...b, 'on': v} : b])),
                ),
              ]),
            ),
          ),
      ])),
    );
  }

  Future<void> _push(Widget page) async {
    await Navigator.push(context, MaterialPageRoute(builder: (_) => page));
    final s = await _call('status');
    if (s is Map) _status(s);
  }

  void _open(String title, List<Widget> Function(BuildContext) rows) => _push(_Page(host: this, title: title, rows: rows));

  void _bibSet(String line) => _call('bibSetting', {'line': line});

  void _openAsk() => _open(tr('Ask', 'Küsi', 'Спросить'), (ctx) => [
        const _Big('mic'),
        Text(tr('Hold a finger on Bib in “Ask” and talk: it answers right on the screen.', 'Hoia sõrme Bibil rakenduses „Küsi“ ja räägi: ta vastab otse ekraanil.', 'Зажми палец на Бибе в «Спросить» и говори: он ответит прямо на экране.'),
            style: TextStyle(fontSize: 16, height: 1.4, color: P.text)),
        const SizedBox(height: 16),
        _Status(done: st['askReady'] == true, good: tr('All set', 'Kõik valmis', 'Всё готово'), bad: _linked ? tr('This Bib has no key for answers', 'Sellel Bibil pole vastuste võtit', 'У этого Биба нет ключа для ответов') : tr('I’ll check when Bib is connected', 'Kontrollin, kui Bib on ühendatud', 'Проверю, когда Биб на связи')),
        const SizedBox(height: 8),
        if (st['mic'] != true)
          _Need(done: false, title: tr('Speech recognition', 'Kõnetuvastus', 'Распознавание речи'), note: tr('The phone turns your voice into text', 'Telefon muudab sinu hääle tekstiks', 'Телефон превращает твой голос в текст'), action: tr('Allow', 'Luba', 'Разрешить'), onTap: () => _call('micPermission')),
        Theme(
          data: Theme.of(ctx).copyWith(dividerColor: Colors.transparent),
          child: ExpansionTile(
            tilePadding: EdgeInsets.zero,
            iconColor: P.faint,
            collapsedIconColor: P.faint,
            title: Text(tr('Not answering?', 'Ei vasta?', 'Не отвечает?'), style: TextStyle(color: P.text)),
            children: [
              Align(
                alignment: Alignment.centerLeft,
                child: Padding(
                  padding: const EdgeInsets.only(bottom: 12),
                  child: Text(
                      tr('• After restarting the phone, open this app once.\n• The phone needs internet.\n• Your question goes to Claude (Anthropic) as text; up to 20 questions a day.', '• Pärast telefoni taaskäivitamist ava see äpp korra.\n• Telefonis peab olema internet.\n• Küsimus läheb tekstina Claude’ile (Anthropic); päevas kuni 20 küsimust.', '• После перезагрузки телефона открой это приложение один раз.\n'
            '• На телефоне нужен интернет.\n'
            '• Вопрос текстом уходит в Claude (Anthropic); в день можно до 20 вопросов.'),
                      style: TextStyle(color: P.sub, height: 1.5)),
                ),
              ),
            ],
          ),
        ),
      ]);

  void _openCamera() => _open(tr('Camera', 'Kaamera', 'Камера'), (ctx) {
        final input = st['input'] as num?;
        return [
          const _Big('camera', Color(0xFF6F96F2)),
          Text(tr('Press the button on Bib and the phone takes a photo: it sees Bib as a tiny keyboard.', 'Vajuta Bibil nuppu ja telefon teeb pildi: ta näeb Bibi väikese klaviatuurina.', 'Нажми кнопку на Бибе, и телефон сделает снимок: он видит Биба как маленькую клавиатуру.'),
              style: TextStyle(fontSize: 16, height: 1.4, color: P.text)),
          const SizedBox(height: 16),
          _Status(
              done: input == 1,
              good: tr('The shutter works', 'Päästik töötab', 'Затвор работает'),
              bad: input == 0 ? tr('The phone is not listening to Bib yet', 'Telefon ei kuula Bibi veel', 'Телефон пока не слушает Биба') : (_linked ? tr('I’ll check when the phone answers', 'Kontrollin, kui telefon vastab', 'Проверю, когда телефон ответит') : tr('I’ll check when Bib is connected', 'Kontrollin, kui Bib on ühendatud', 'Проверю, когда Биб на связи'))),
          const SizedBox(height: 16),
          if (input != 1)
            _Section(title: tr('How to turn it on', 'Kuidas sisse lülitada', 'Как включить'), children: [
              Text(tr('1. Open the Bluetooth settings\n2. Tap the settings icon next to Bib\n3. Turn on “Input” (on Samsung: “Input device”)', '1. Ava Bluetoothi seaded\n2. Vajuta Bibi kõrval seadete ikooni\n3. Lülita sisse „Sisend“ (Samsungil „Sisendseade“)', '1. Открой настройки Bluetooth\n2. Нажми значок настроек рядом с Бибом\n3. Включи «Ввод» (на Samsung — «Устройство ввода»)'),
                  style: TextStyle(height: 1.6, color: P.text)),
              const SizedBox(height: 12),
              _Pill(label: tr('Open Bluetooth settings', 'Ava Bluetoothi seaded', 'Открыть настройки Bluetooth'), onTap: () => _call('bluetoothSettings')),
              const SizedBox(height: 6),
            ])
          else
            Text(tr('Open the camera on the phone and “Camera” on Bib.', 'Ava telefonis kaamera ja Bibil „Kaamera“.', 'Открой камеру на телефоне и «Камеру» на Бибе.'), style: TextStyle(color: P.sub)),
        ];
      });

  void _openWeather() => _open(tr('Weather', 'Ilm', 'Погода'), (_) => [_Section(title: tr('Towns', 'Linnad', 'Города'), children: _weatherRows())]);

  void _openFriend() => _open(tr('Friend', 'Sõber', 'Друг'), (_) => [const _Big('friend', Color(0xFFB27FE8)), ..._farRows(_state())]);

  /// Phone calls on Bib (BibCalls.kt): off until switched on here; the first time Android asks in its own window.
  void _openCalls() => _open(tr('Phone calls', 'Telefonikõned', 'Звонки'), (ctx) {
        final can = st['callsCan'] == true, dim = TextStyle(color: P.sub, height: 1.4);
        return [
          const _Big('phone', Color(0xFF3FBF7F)),
          Text(
              tr('Bib shows who is calling. You can silence the ringing or decline on him; you answer on the phone.',
                  'Bib näitab, kes helistab. Temal saad helina vaigistada või kõnest keelduda; vastad telefonis.',
                  'Биб показывает, кто звонит. На нём можно выключить звук звонка или отклонить; ответить — на телефоне.'),
              style: TextStyle(fontSize: 16, height: 1.4, color: P.text)),
          const SizedBox(height: 16),
          _Section(title: tr('Calls', 'Kõned', 'Звонки'), children: [
            SwitchListTile(
              contentPadding: EdgeInsets.zero,
              value: st['calls'] == true,
              onChanged: !can || st['address'] == null
                  ? null
                  : (v) async {
                      final s = await _call('calls', {'on': v});
                      if (s is Map) setState(() => st = Map<String, dynamic>.from(s));
                    },
              title: Text(tr('Calls on Bib', 'Kõned Bibil', 'Звонки на Бибе'), style: TextStyle(color: P.text)),
              subtitle: !can ? Text(tr('Needs Android 12 or newer', 'Vajab Android 12 või uuemat', 'Нужен Android 12 или новее'), style: TextStyle(color: P.sub)) : null,
            ),
          ]),
          if (st['callsFailed'] == true)
            Padding(
              padding: const EdgeInsets.only(bottom: 14),
              child: Text(tr('Android couldn’t connect Bib for calls. Check that Bib is on and nearby, and try again.', 'Android ei saanud Bibi kõnede jaoks ühendada. Kontrolli, et Bib on sees ja lähedal, ja proovi uuesti.', 'Android не смог подключить Биба для звонков. Проверь, что Биб включён и рядом, и попробуй ещё раз.'),
                  style: TextStyle(color: P.accentText)),
            ),
          if (can && st['calls'] != true)
            Text(
                tr('The first time, Android asks to connect Bib as a watch. Its list also names contacts and messages: this app doesn’t use those. Calls in WhatsApp, Telegram and other apps don’t come to Bib.',
                    'Esimesel korral küsib Android luba ühendada Bib kellana. Loendis on ka kontaktid ja sõnumid: neid see äpp ei kasuta. WhatsAppi, Telegrami ja teiste äppide kõned Bibile ei tule.',
                    'В первый раз Android спросит, подключить ли Биба как часы. В его списке есть контакты и сообщения: приложение их не использует. Звонки из WhatsApp, Telegram и других приложений на Биба не приходят.'),
                style: dim),
        ];
      });

  void _openNotes() => _open(tr('Notifications', 'Teavitused', 'Уведомления'), (ctx) => [
        const _Big('note', Color(0xFFE0A630)),
        if (st['access'] != true)
          _Need(done: false, title: tr('Notification access', 'Juurdepääs teavitustele', 'Доступ к уведомлениям'), note: tr('Without it Bib can’t see notifications', 'Ilma selleta Bib teavitusi ei näe', 'Без него Биб не видит уведомления'), action: tr('Open', 'Ava', 'Открыть'), onTap: () => _call('notificationAccess')),
        _Section(title: tr('Show on Bib', 'Näita Bibil', 'Показывать на Бибе'), children: [
          SwitchListTile(
            contentPadding: EdgeInsets.zero,
            value: st['forward'] != false,
            onChanged: (v) async {
              final s = await _call('forward', {'on': v});
              if (s is Map) setState(() => st = Map<String, dynamic>.from(s));
            },
            title: Text(tr('Send to Bib', 'Saada Bibile', 'Присылать на Биба'), style: TextStyle(color: P.text)),
            subtitle: Text(tr('What you read on Bib disappears from the phone too', 'Bibil loetu kaob ka telefonist', 'Прочитанное на Бибе пропадает и с телефона'), style: TextStyle(color: P.sub)),
          ),
          ListTile(
            contentPadding: EdgeInsets.zero,
            enabled: st['forward'] != false,
            title: Text(tr('Which apps', 'Millised äpid', 'Какие приложения'), style: TextStyle(color: P.text)),
            subtitle: Text(((st['muted'] as num?)?.toInt() ?? 0) == 0 ? tr('All', 'Kõik', 'Все') : tr('Switched off: ${st['muted']}', 'Välja lülitatud: ${st['muted']}', 'Выключено: ${st['muted']}'), style: TextStyle(color: P.sub)),
            trailing: Ico('next', size: 20, color: P.faint),
            onTap: () => _push(_AppsPage(call: _call)),
          ),
          if (st['forward'] != false)
            _choice(tr('When', 'Millal', 'Когда'), (st['when'] as num?)?.toInt() ?? 0, {
              0: tr('Always', 'Alati', 'Всегда'),
              1: tr('Only when the phone is locked', 'Ainult kui telefon on lukus', 'Только когда телефон заблокирован'),
            }, (v) async {
              final s = await _call('notifyWhen', {'v': v});
              if (s is Map) setState(() => st = Map<String, dynamic>.from(s));
            }),
        ]),
        ValueListenableBuilder<Map<String, dynamic>?>(
          valueListenable: bib,
          builder: (_, p, __) => p == null
              ? const SizedBox.shrink()
              : _Section(title: tr('What Bib’s screen shows', 'Mida Bibi ekraan näitab', 'Что видно на экране Биба'), children: [
                  _choice(tr('Notifications', 'Teavitused', 'Уведомления'), (p['privacy'] as num).toInt(), {
                    1: tr('Hidden: the text only when you open it', 'Peidetud: tekst alles avamisel', 'Скрыто: текст — когда откроешь'),
                    0: tr('Open: everything at once', 'Avatud: kõik kohe', 'Открыто: всё сразу'),
                    2: tr('Off: don’t send to Bib', 'Väljas: ära saada Bibile', 'Выключены: не отправлять на Биба'),
                  }, (v) => _bibSet('privacy $v')),
                  Text(tr('Bib never keeps codes, passwords or bank messages.', 'Koode, paroole ja pangateateid Bib ei salvesta kunagi.', 'Коды, пароли и банки Биб не сохраняет ни в каком режиме.'), style: TextStyle(color: P.faint, fontSize: 12)),
                ]),
        ),
      ]);

  @override
  Widget build(BuildContext context) {
    if (st.isNotEmpty && st['lang'] == null) return _FirstLanguage(onPick: _setLang);
    final name = st['name'] as String?;
    final state = _state();
    final missing = _missing;
    return Scaffold(
      body: Container(
        decoration: BoxDecoration(
          gradient: RadialGradient(center: const Alignment(0, -1.1), radius: 1.05, colors: [P.glow, P.glow.withAlpha(0)]),
        ),
        child: SafeArea(
          child: ListView(controller: homeScroll, padding: const EdgeInsets.fromLTRB(18, 0, 18, 28), children: [
            SizedBox(
              height: 64,
              child: Row(children: [
                Text(tr('Bib', 'Bib', 'Биб'), style: TextStyle(fontSize: 20, fontWeight: FontWeight.w700, color: P.text)),
                const Spacer(),
                _RoundIcon('book', label: tr('Guide', 'Juhend', 'Инструкция'), onTap: () => _push(const _ManualPage())),
                const SizedBox(width: 6),
                _RoundIcon('sliders', label: tr('Settings', 'Seaded', 'Настройки'), dot: missing > 0, onTap: () => _push(_AppSettingsPage(host: this))),
              ]),
            ),
            if (!supported)
              Card(
                child: Padding(
                  padding: const EdgeInsets.all(18),
                  child: Text(tr('On this phone the app can’t talk to Bib yet: Android only for now.', 'Selles telefonis ei oska äpp veel Bibiga suhelda: praegu ainult Android.', 'На этом телефоне приложение пока не умеет связываться с Бибом: сейчас это только Android.'),
                      style: TextStyle(color: P.text)),
                ),
              ),
            if (rel['appNew'] != null) _appUpdate(),
            _hero(name, state),
            const SizedBox(height: 22),
            if (_bibUpdateOnTop)
              _Section(title: tr('Bib update', 'Bibi uuendus', 'Обновление Биба'), children: _updateRows(state))
            else if (_bibHasNew && !_appBusy)
              Card(
                child: Padding(
                  padding: const EdgeInsets.fromLTRB(16, 10, 10, 10),
                  child: Row(children: [
                    Ico('update', color: P.accentText),
                    const SizedBox(width: 12),
                    Expanded(child: Text(tr('New firmware ${rel['firmwareNew']} for ${name ?? 'Bib'}', 'Uus püsivara ${rel['firmwareNew']} (${name ?? 'Bib'})', 'Для ${name ?? 'Биба'} есть новая прошивка ${rel['firmwareNew']}'), style: TextStyle(color: P.text))),
                    _SmallPill(tr('Update', 'Uuenda', 'Обновить'), state == 'on' ? () => _call('updateBib') : null),
                  ]),
                ),
              ),
            if (state == 'pairing' || state == 'pairfail')
              Card(
                child: Padding(
                  padding: const EdgeInsets.all(18),
                  child: Text(
                      state == 'pairing'
                          ? tr('Check the 6 digits: they must match on Bib and in Android’s window. Then press Bib’s top button and “Pair” here.', 'Võrdle 6 numbrit: Bibil ja Androidi aknas peavad need kattuma. Siis vajuta Bibi ülemist nuppu ja siin „Seo“.', 'Сверь 6 цифр: на Бибе и в окне Android они должны совпадать. Потом нажми верхнюю кнопку '
            'Биба и «Создать пару» здесь.')
                          : tr('Forget Bib in the phone’s Bluetooth settings. On Bib: swipe down, hold the Bluetooth button and tap “forget all”. Then pick it here again.', 'Unusta Bib telefoni Bluetoothi seadetes. Bibil: tõmba alla, hoia Bluetoothi nuppu ja vajuta „unusta kõik“. Siis vali ta siin uuesti.', 'Забудь Биба в настройках Bluetooth телефона. На Бибе: свайп вниз, подержи кнопку Bluetooth '
            'и нажми «забыть всё». Потом выбери его здесь снова.'),
                      style: TextStyle(color: P.text)),
                ),
              ),
            if (missing > 0)
              Card(
                child: InkWell(
                  borderRadius: BorderRadius.circular(22),
                  onTap: () => _push(_AppSettingsPage(host: this)),
                  child: Padding(
                    padding: const EdgeInsets.fromLTRB(16, 14, 14, 14),
                    child: Row(children: [
                      const CircleAvatar(radius: 5, backgroundColor: _accent),
                      const SizedBox(width: 12),
                      Expanded(child: Text(tr('Still to set up: $missing', 'Veel seadistada: $missing', 'Осталось настроить: $missing'), style: TextStyle(fontSize: 15, color: P.text))),
                      Ico('next', size: 18, color: P.faint),
                    ]),
                  ),
                ),
              ),
            if (name != null) ...[_weatherCard(), const SizedBox(height: 14), _alarmCard(), const SizedBox(height: 14), _listCard()],
          ]),
        ),
      ),
    );
  }
}

/// A page opened from the home screen: it is drawn again whenever the state changes.
class _Page extends StatelessWidget {
  const _Page({required this.host, required this.title, required this.rows});
  final _HomePageState host;
  final String title;
  final List<Widget> Function(BuildContext) rows;

  @override
  Widget build(BuildContext context) => Scaffold(
        appBar: AppBar(leading: const _Back(), title: Text(title)),
        body: ListenableBuilder(
          listenable: host.changes,
          builder: (ctx, _) => ListView(padding: const EdgeInsets.all(18), children: rows(ctx)),
        ),
      );
}

/// A choice of one, as a drop-down under its label.
Widget _choice(String label, int value, Map<int, String> choices, void Function(int) pick) => Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Text(label, style: TextStyle(color: P.sub)),
        DropdownButton<int>(
          isExpanded: true,
          value: choices.containsKey(value) ? value : null,
          items: [for (final c in choices.entries) DropdownMenuItem(value: c.key, child: Text(c.value))],
          onChanged: (v) => v == null ? null : pick(v),
        ),
      ],
    );

/// What Bib notices, as the web panel lists it: the feature's number (ui/bib.h BIB_F_*), its name, what it does, its icon.
List<(int, String, String, String, Color)> get _features => [
  (0, tr('Shake', 'Raputamine', 'Тряска'), tr('Shake it and it gets dizzy', 'Raputad, ja pea hakkab ringi käima', 'Встряхнёшь — закружится голова'), 'shake', Color(0xFFE0A630)),
  (1, tr('Blowing', 'Puhumine', 'Подуть'), tr('Blow into the mic and it squints', 'Puhud mikrofoni, ja ta kissitab', 'Подуешь в микрофон — зажмурится'), 'wind', Color(0xFF4FB8D8)),
  (2, tr('Sleep face down', 'Uni, ekraan allpool', 'Сон экраном вниз'), tr('Lay it face down: it sleeps and the screen goes dark', 'Paned ekraaniga alla, ja ta uinub ning ekraan kustub', 'Положишь экраном вниз — уснёт и погасит экран'), 'facedown', Color(0xFF6F96F2)),
  (3, tr('Sound', 'Heli', 'Звук'), tr('Beeps, purrs and grumbles', 'Piiksub, nurrub ja toriseb', 'Пищит, мурчит и ворчит'), 'sound', _accent),
  (4, tr('Charging', 'Laadimine', 'Зарядка'), tr('Happy on the charger (but not fed by it)', 'Laadijal rõõmus (aga kõht täis ei saa)', 'На зарядке радуется (но не наедается)'), 'bolt', Color(0xFF3FBF7F)),
  (6, tr('Loud noises', 'Valjud helid', 'Громкие звуки'), tr('A bang nearby startles it', 'Pauk läheduses ehmatab teda', 'Хлопок рядом его пугает'), 'bang', Color(0xFFE5607A)),
  (7, tr('Friend nearby', 'Sõber lähedal', 'Друг рядом'), tr('Notices the other Bib and gets its feelings', 'Märkab teist Bibi ja saab tema tundeid', 'Замечает второго Биба и получает его чувства'), 'friend', Color(0xFFB27FE8)),
  (9, tr('Step goal', 'Sammueesmärk', 'Цель по шагам'), tr('5000 a day: it asks for a walk and is glad when they are made', '5000 päevas: kutsub jalutama ja rõõmustab, kui käes', '5000 в день: зовёт гулять и радуется, когда набрано'), 'steps', Color(0xFF3FBF7F)),
  (10, tr('Morning weather', 'Hommikune ilm', 'Погода утром'), tr('Says good morning with the forecast', 'Ütleb tere hommikust ja ilma', 'Здоровается утром и говорит прогноз'), 'sun', Color(0xFFE0A630)),
  (8, tr('Pocket lock by itself', 'Taskulukk ise', 'Блокировка в кармане'), tr('Carried with the screen off, it locks. To open: a button, then hold the circle', 'Kaasas kandes, ekraan kustunud, läheb ise lukku. Avamiseks nupp, siis hoia ringi', 'На ходу с погасшим экраном блокируется сам. Открыть: кнопка, затем удержать круг'), 'lock', Color(0xFF8FA3B8)),
];

const _nightTint = Color(0xFF8A7FF0);

/// A switch at the end of a row.
Widget _toggle(bool on, void Function(bool) set) => Switch(value: on, onChanged: set);

/// Bib's own settings, kept on the keychain (the web panel has the same), then the phone's: what it may do, the update.
class _SettingsPage extends StatefulWidget {
  const _SettingsPage({required this.host});
  final _HomePageState host;

  @override
  State<_SettingsPage> createState() => _SettingsPageState();
}

class _SettingsPageState extends State<_SettingsPage> {
  double? dragged; // the brightness under the finger
  final btName = TextEditingController();
  String? named; // the name the field was last filled with

  _HomePageState get h => widget.host;

  @override
  void initState() {
    super.initState();
    h.bib.addListener(_named);
    _named();
  }

  /// Bib's name into the field, when it is a new one: what is being typed is not written over otherwise.
  void _named() {
    final name = h.bib.value?['btname'] as String?;
    if (name != null && name != named) btName.text = named = name;
  }

  @override
  void dispose() {
    h.bib.removeListener(_named);
    btName.dispose();
    super.dispose();
  }

  /// Latin only: other letters show as squares on some phones and computers.
  static final _latin = RegExp(r'[^A-Za-z0-9 ._-]');

  void _rename() {
    var name = btName.text.replaceAll(_latin, '').trim();
    if (name.length > 18) name = name.substring(0, 18).trim();
    if (name.isEmpty) name = 'Bib';
    FocusScope.of(context).unfocus();
    btName.text = name;
    h._bibSet('btname $name');
  }

  static Map<int, String> get _sleeps => {
    15: tr('After 15 seconds', '15 sekundi pärast', 'Через 15 секунд'),
    30: tr('After 30 seconds', '30 sekundi pärast', 'Через 30 секунд'),
    60: tr('After 1 minute', '1 minuti pärast', 'Через 1 минуту'),
    120: tr('After 2 minutes', '2 minuti pärast', 'Через 2 минуты'),
    300: tr('After 5 minutes', '5 minuti pärast', 'Через 5 минут'),
    0: tr('Never (the battery drains fast)', 'Mitte kunagi (aku saab kiiresti tühjaks)', 'Никогда (батарея сядет быстро)'),
  };

  /// One of a few, from a sheet that slides up.
  Future<void> _choose(String title, int value, Map<int, String> choices, void Function(int) pick) async {
    final v = await showModalBottomSheet<int>(
      context: context,
      backgroundColor: P.card,
      showDragHandle: true,
      builder: (ctx) => SafeArea(
        child: Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.stretch, children: [
          Padding(
            padding: const EdgeInsets.fromLTRB(24, 0, 24, 8),
            child: Text(title, style: TextStyle(fontSize: 17, fontWeight: FontWeight.w600, color: P.text)),
          ),
          for (final c in choices.entries)
            InkWell(
              onTap: () => Navigator.pop(ctx, c.key),
              child: Padding(
                padding: const EdgeInsets.symmetric(horizontal: 24, vertical: 15),
                child: Row(children: [
                  Expanded(child: Text(c.value, style: TextStyle(fontSize: 16, color: P.text))),
                  if (c.key == value) Ico('check', size: 20, color: P.accentText),
                ]),
              ),
            ),
          const SizedBox(height: 8),
        ]),
      ),
    );
    if (v != null) pick(v);
  }

  List<Widget> _bibGroups(Map<String, dynamic> p) {
    final bright = dragged ?? (p['bright'] as num).toDouble().clamp(10, 100);
    final feat = (p['feat'] as List?) ?? const [];
    final power = (p['power'] as num).toInt();
    final eco = p['eco'] == true;
    return [
      _Group(tr('Menu', 'Menüü', 'Меню'), [
        _Row(
          icon: 'apps',
          title: tr('Apps on Bib', 'Rakendused Bibil', 'Приложения на Бибе'),
          sub: tr('Their order, what goes under “Other”, what is hidden', 'Järjekord, mis läheb „Muu“ alla, mis peidetakse', 'Порядок, что убрать в «Прочее», что скрыть'),
          onTap: () => h._push(_MenuPage(host: h)),
        ),
      ]),
      _Group(tr('Screen and sleep', 'Ekraan ja uni', 'Экран и сон'), [
        Column(children: [
          _Row(
            icon: 'sun',
            tint: const Color(0xFFE0A630),
            title: tr('Brightness', 'Heledus', 'Яркость'),
            trailing: Text('${bright.round()}%', style: TextStyle(fontSize: 15, fontWeight: FontWeight.w600, color: P.sub)),
          ),
          Padding(
            padding: const EdgeInsets.fromLTRB(42, 0, 2, 6),
            child: Semantics(label: tr('Brightness', 'Heledus', 'Яркость'), child: Slider(
              value: bright.toDouble(),
              min: 10,
              max: 100,
              divisions: 18,
              onChanged: (v) => setState(() => dragged = v),
              onChangeEnd: (v) async {
                await h._call('bibSetting', {'line': 'bright ${v.round()}'});
                if (mounted) setState(() => dragged = null);
              },
            )),
          ),
        ]),
        _Row(
          icon: 'clock',
          tint: const Color(0xFF6F96F2),
          title: tr('Sleep when left alone', 'Uinub, kui ei puututa', 'Засыпать, если не трогать'),
          sub: _sleeps[power] ?? tr('$power s', '$power s', '$power с'),
          onTap: () => _choose(tr('Fall asleep when Bib is left alone', 'Uinub, kui Bibi ei puututa', 'Засыпать, если Биба не трогать'), power, _sleeps, (v) => h._bibSet('power $v')),
        ),
        _Row(
          icon: 'leaf',
          tint: const Color(0xFF3FBF7F),
          title: tr('Power saving', 'Energiasääst', 'Энергосбережение'),
          sub: tr('Less smooth, no microphone, no Bluetooth while asleep', 'Vähem sujuvust, mikrofonita, une ajal Bluetoothita', 'Меньше плавности, без микрофона, во сне без Bluetooth'),
          onTap: () => h._bibSet('eco ${eco ? 0 : 1}'),
          trailing: _toggle(eco, (v) => h._bibSet('eco ${v ? 1 : 0}')),
        ),
      ]),
      _Group(tr('At night', 'Öösel', 'Ночью'), h._nightRows(h._state())),
      _Group(tr('What Bib notices', 'Mida Bib märkab', 'Что Биб замечает'), [
        for (final (i, title, note, icon, tint) in _features)
          if (i < feat.length)
            _Row(
              icon: icon,
              tint: tint,
              title: title,
              sub: note,
              onTap: () => h._bibSet('feat $i ${feat[i] == true ? 0 : 1}'),
              trailing: _toggle(feat[i] == true, (v) => h._bibSet('feat $i ${v ? 1 : 0}')),
            ),
      ]),
      _Group(tr('Bluetooth name', 'Bluetoothi nimi', 'Имя в Bluetooth'), [
        Padding(
          padding: const EdgeInsets.fromLTRB(16, 14, 12, 14),
          child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
            Row(children: [
              Container(
                width: 36,
                height: 36,
                decoration: BoxDecoration(color: _accent.withAlpha(P.dark ? 40 : 30), borderRadius: BorderRadius.circular(11)),
                child: const Center(child: Ico('tag', size: 20, color: _accent)),
              ),
              const SizedBox(width: 14),
              Expanded(
                child: TextField(
                  controller: btName,
                  onSubmitted: (_) => _rename(),
                  inputFormatters: [FilteringTextInputFormatter.deny(_latin), LengthLimitingTextInputFormatter(18)],
                  style: TextStyle(fontSize: 16, color: P.text),
                  decoration: InputDecoration.collapsed(hintText: 'Bib', hintStyle: TextStyle(color: P.faint)),
                ),
              ),
              _SmallPill(tr('Save', 'Salvesta', 'Сохранить'), _rename),
            ]),
            const SizedBox(height: 10),
            Text(tr('Latin letters, digits, space and . _ -, up to 18 characters. This is how the phone and computer see Bib.', 'Ladina tähed, numbrid, tühik ja . _ -, kuni 18 märki. Nii näevad Bibi telefon ja arvuti.', 'Латинские буквы, цифры, пробел и . _ -, до 18 знаков. Так Биба видят телефон и компьютер.'),
                style: TextStyle(fontSize: 12, height: 1.4, color: P.faint)),
          ]),
        ),
      ]),
    ];
  }

  @override
  Widget build(BuildContext context) => Scaffold(
        appBar: AppBar(leading: const _Back(), title: Text(tr('${h.st['name'] ?? ''} settings', '${h.st['name'] ?? ''} seaded', 'Настройки ${h.st['name'] ?? ''}').trim())),
        body: ListenableBuilder(
          listenable: Listenable.merge([h.changes, h.bib]),
          builder: (_, __) {
            final p = h.bib.value;
            return ListView(padding: const EdgeInsets.fromLTRB(18, 4, 18, 32), children: [
              if (p != null)
                ..._bibGroups(p)
              else ...[
                Padding(
                  padding: const EdgeInsets.fromLTRB(4, 0, 4, 16),
                  child: Text(tr('Brightness, sleep and name can be set when Bib is connected.', 'Heledust, und ja nime saab seada, kui Bib on ühendatud.', 'Яркость, сон и имя настраиваются, когда Биб на связи.'), style: TextStyle(color: P.sub)),
                ),
                _Group(tr('At night', 'Öösel', 'Ночью'), h._nightRows(h._state())),
              ],
            ]);
          },
        ),
      );
}

/// The apps of Bib's menu by their ids (ui/apps.c), as Bib calls them (ui/words.h).
Map<String, String> get _menuNames => {
  'clock': tr('Clock', 'Kell', 'Часы'),
  'weather': tr('Weather', 'Ilm', 'Погода'),
  'list': tr('Notes', 'Märkmed', 'Заметки'),
  'cal': tr('Calendar', 'Kalender', 'Календарь'),
  'friend': tr('Friend', 'Sõber', 'Друг'),
  'ask': tr('Ask', 'Küsi', 'Спросить'),
  'noise': tr('Sound meter', 'Müramõõtja', 'Шумомер'),
  'alarm': tr('Alarm', 'Äratus', 'Будильник'),
  'timer': tr('Timer', 'Taimer', 'Таймер'),
  'stopwatch': tr('Stopwatch', 'Stopper', 'Секундомер'),
  'games': tr('Games', 'Mängud', 'Игры'),
  'music': tr('Music', 'Muusika', 'Музыка'),
  'camera': tr('Camera', 'Kaamera', 'Камера'),
  'remote': tr('Remote', 'Pult', 'Пульт'),
  'qr': tr('QR codes', 'QR-koodid', 'QR-коды'),
  'gallery': tr('Gallery', 'Galerii', 'Галерея'),
};

/// Bib's menu: drag an app up or down, past «Other» to put it away there, past «Hidden» to take it out of the menu.
class _MenuPage extends StatefulWidget {
  const _MenuPage({required this.host});
  final _HomePageState host;

  @override
  State<_MenuPage> createState() => _MenuPageState();
}

class _MenuPageState extends State<_MenuPage> {
  static const _other = '>other', _hidden = '>hidden'; // the two headings, as rows that stay put

  _HomePageState get h => widget.host;

  @override
  void initState() {
    super.initState();
    h._bibSet('menu'); // Bib says how it is now
  }

  /// "a,b|c|d" as one column: a, b, the «Other» heading, c, the «Hidden» heading, d.
  List<String> _rows(String spec) {
    final parts = spec.split('|');
    List<String> ids(int i) => i < parts.length ? parts[i].split(',').where((s) => s.isNotEmpty).toList() : [];
    return [...ids(0), _other, ...ids(1), _hidden, ...ids(2)];
  }

  String _spec(List<String> rows) {
    final a = rows.indexOf(_other), b = rows.indexOf(_hidden);
    return [rows.sublist(0, a), rows.sublist(a + 1, b), rows.sublist(b + 1)].map((p) => p.join(',')).join('|');
  }

  void _send(String line) {
    if (line != 'menu -') setState(() => h.st['menu'] = line.substring(5));
    h._bibSet(line);
  }

  void _move(List<String> rows, int from, int to) {
    final next = List.of(rows);
    next.insert(to, next.removeAt(from));
    // «Other» stays above «Hidden», and one app at least stays within reach
    if (next.indexOf(_other) > next.indexOf(_hidden) || next.indexOf(_hidden) < 2) return;
    _send('menu ${_spec(next)}');
  }

  Widget _heading(String title, String note) => Padding(
        padding: const EdgeInsets.fromLTRB(4, 18, 4, 8),
        child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
          Text(title, style: TextStyle(fontSize: 13, fontWeight: FontWeight.w600, color: P.sub)),
          Text(note, style: TextStyle(fontSize: 12, color: P.faint)),
        ]),
      );

  @override
  Widget build(BuildContext context) => Scaffold(
        appBar: AppBar(leading: const _Back(), title: Text(tr('Apps on Bib', 'Rakendused Bibil', 'Приложения на Бибе'))),
        body: ListenableBuilder(
          listenable: h.changes,
          builder: (_, __) {
            final spec = h.st['menu'] as String?;
            if (spec == null) {
              return Padding(
                padding: const EdgeInsets.all(22),
                child: Text(
                  h._linked
                      ? tr('Reading the menu from Bib… If nothing appears, update Bib.', 'Loen menüüd Bibilt… Kui midagi ei ilmu, uuenda Bibi.', 'Читаю меню с Биба… Если ничего не появляется, обнови Биба.')
                      : tr('Appears when Bib is connected.', 'Ilmub, kui Bib on ühendatud.', 'Появится, когда Биб на связи.'),
                  style: TextStyle(color: P.sub),
                ),
              );
            }
            final rows = _rows(spec), names = _menuNames;
            final friend = h.st['friendName'] as String? ?? '';
            if (friend.isNotEmpty) names['friend'] = friend; // Bib's menu shows the friend's own name
            return ReorderableListView(
              padding: const EdgeInsets.fromLTRB(18, 4, 18, 32),
              buildDefaultDragHandles: false,
              onReorderItem: (from, to) => _move(rows, from, to),
              proxyDecorator: (child, index, animation) => Material(color: P.card, elevation: 6, borderRadius: BorderRadius.circular(14), child: child),
              header: Text(tr('Hold the lines and drag. Bib changes at once.', 'Hoia triipudest ja lohista. Bib muutub kohe.', 'Тяни за полоски. Биб меняется сразу.'), style: TextStyle(color: P.sub)),
              footer: Align(
                alignment: Alignment.centerLeft,
                child: TextButton(onPressed: () => _send('menu -'), child: Text(tr('As it was at first', 'Taasta algne', 'Вернуть как было'))),
              ),
              children: [
                for (final (i, id) in rows.indexed)
                  if (id == _other)
                    KeyedSubtree(key: const ValueKey(_other), child: _heading(tr('Under “Other”', '„Muu“ all', 'В «Прочем»'), tr('One row at the end of the menu opens them', 'Menüü viimane rida avab need', 'Открываются последней строкой меню')))
                  else if (id == _hidden)
                    KeyedSubtree(key: const ValueKey(_hidden), child: _heading(tr('Hidden', 'Peidetud', 'Скрытые'), tr('Not in Bib’s menu', 'Pole Bibi menüüs', 'Их нет в меню Биба')))
                  else
                    Row(key: ValueKey(id), children: [
                      ReorderableDragStartListener(
                        index: i,
                        child: SizedBox.square(dimension: 48, child: Center(child: Ico('drag', size: 20, color: P.faint))),
                      ),
                      Expanded(child: Text(names[id] ?? id, style: TextStyle(fontSize: 16, color: i > rows.indexOf(_hidden) ? P.faint : P.text))),
                    ]),
              ],
            );
          },
        ),
      );
}

/// What was just removed with one tap, and a way back.
void _undo(BuildContext context, String what, VoidCallback back) => ScaffoldMessenger.of(context)
  ..hideCurrentSnackBar()
  ..showSnackBar(SnackBar(
      persist: false,
      content: Text(what),
      action: SnackBarAction(label: tr('Undo', 'Võta tagasi', 'Вернуть'), onPressed: back)));

/// What a camera reads in these codes: the special letters of their forms are escaped with a backslash.
String _qrEscape(String s) => s.replaceAllMapped(RegExp(r'[\\;,:"]'), (m) => '\\${m[0]}');

/// Bib keeps up to eight codes, a name of 32 bytes and 200 bytes of text each (ui/qr.h).
const _qrMax = 8, _qrNameBytes = 32, _qrDataBytes = 200;

/// «Gallery»: the photos Bib keeps (ui/gallery.h). Pick several at once; each keeps as many pixels as fit a size cap, cut into
/// tiles and sent. On Bib two fingers zoom. Taps here pick photos, and one button takes the picked ones off Bib.
class _GalleryPage extends StatefulWidget {
  const _GalleryPage({required this.host});
  final _HomePageState host;

  @override
  State<_GalleryPage> createState() => _GalleryPageState();
}

class _GalleryPageState extends State<_GalleryPage> {
  final picked = <int>{};

  Future<void> _remove() async {
    final n = picked.length;
    final yes = await showDialog<bool>(
        context: context,
        builder: (c) => AlertDialog(
              title: Text(n == 1
                  ? tr('Remove this photo from Bib?', 'Kas eemaldada see foto Bibilt?', 'Убрать это фото с Биба?')
                  : tr('Remove $n photos from Bib?', 'Kas eemaldada Bibilt $n fotot?', 'Убрать с Биба фото: $n?')),
              actions: [
                TextButton(onPressed: () => Navigator.pop(c, false), child: Text(tr('Cancel', 'Tühista', 'Отмена'))),
                TextButton(onPressed: () => Navigator.pop(c, true), child: Text(tr('Remove', 'Eemalda', 'Убрать'))),
              ],
            ));
    if (yes != true) return;
    final ids = picked.toList();
    setState(picked.clear);
    await widget.host._call('galleryDelete', {'ids': ids});
  }

  @override
  Widget build(BuildContext context) {
    final h = widget.host;
    return Scaffold(
      appBar: AppBar(leading: const _Back(), title: Text(tr('Gallery', 'Galerii', 'Галерея'))),
      body: ListenableBuilder(
        listenable: h.changes,
        builder: (ctx, _) {
          final g = h.gal;
          final items = [for (final i in (g['items'] as List? ?? const [])) Map<String, dynamic>.from(i as Map)];
          final max = (g['max'] as num?)?.toInt() ?? 32;
          final busy = g['busy'] == true;
          final total = (g['total'] as num?)?.toInt() ?? 0, done = (g['done'] as num?)?.toInt() ?? 0, pct = (g['percent'] as num?)?.toInt() ?? 0;
          final err = g['error'] as String? ?? '';
          final dim = TextStyle(color: P.sub, height: 1.4);
          return ListView(padding: const EdgeInsets.fromLTRB(18, 4, 18, 32), children: [
            Text(
                tr('Open “Gallery” on Bib. Tap a photo to see it; spread two fingers to zoom in (or double-tap), drag to look around. A page of text stays readable.',
                    'Ava Bibil „Galerii“. Puuduta fotot, et seda näha; suurenda kahe sõrmega (või topeltpuudutusega), lohistades saab ringi vaadata. Tekstileht jääb loetavaks.',
                    'Открой на Бибе «Галерею». Нажми на фото, чтобы открыть; разведи два пальца, чтобы приблизить (или нажми дважды), пальцем можно двигать. Страница с текстом остаётся читаемой.'),
                style: dim),
            const SizedBox(height: 14),
            if (!h._linked)
              Text(tr('Appears when Bib is connected.', 'Ilmub, kui Bib on ühendatud.', 'Появится, когда Биб на связи.'), style: dim)
            else if (g['supported'] != true)
              Text(tr('Reading the photos from Bib… If nothing appears, update Bib.', 'Loen fotosid Bibilt… Kui midagi ei ilmu, uuenda Bibi.', 'Читаю фото с Биба… Если ничего не появляется, обнови Биба.'), style: dim)
            else ...[
              if (busy) ...[
                LinearProgressIndicator(value: total == 0 ? null : (done + pct / 100) / total),
                const SizedBox(height: 8),
                Row(children: [
                  Expanded(
                      child: Text(
                          '${g['note'] ?? ''} ${tr('Photo ${done + 1} of $total', 'Foto ${done + 1} / $total', 'Фото ${done + 1} из $total')}',
                          style: TextStyle(color: P.sub))),
                  TextButton(onPressed: () => h._call('galleryCancel'), child: Text(tr('Cancel', 'Tühista', 'Отмена'))),
                ]),
              ] else
                FilledButton.icon(
                    onPressed: items.length >= max ? null : () => h._call('galleryAdd'),
                    icon: const Ico('plus', size: 18, color: _onAccent),
                    label: Text(tr('Add photos', 'Lisa fotosid', 'Добавить фото'))),
              if (err.isNotEmpty) Padding(padding: const EdgeInsets.only(top: 8), child: Text(err, style: TextStyle(color: P.accentText))),
              const SizedBox(height: 14),
              if (picked.isEmpty)
                SizedBox(height: 40, child: Align(alignment: Alignment.centerLeft, child: Text('${items.length} / $max', style: TextStyle(color: P.sub))))
              else
                SizedBox(
                  height: 40,
                  child: Row(children: [
                    Expanded(child: Text(tr('Picked: ${picked.length}', 'Valitud: ${picked.length}', 'Выбрано: ${picked.length}'), style: TextStyle(color: P.text))),
                    TextButton(onPressed: () => setState(picked.clear), child: Text(tr('Cancel', 'Tühista', 'Отмена'))),
                    TextButton(onPressed: busy ? null : _remove, child: Text(tr('Remove', 'Eemalda', 'Убрать'))),
                  ]),
                ),
              const SizedBox(height: 8),
              GridView.count(
                crossAxisCount: 3,
                mainAxisSpacing: 8,
                crossAxisSpacing: 8,
                shrinkWrap: true,
                physics: const NeverScrollableScrollPhysics(),
                children: [
                  for (final it in items)
                    Semantics(
                      label: tr('Photo', 'Foto', 'Фото'),
                      button: true,
                      selected: picked.contains((it['id'] as num).toInt()),
                      child: GestureDetector(
                      onTap: () => setState(() {
                        final id = (it['id'] as num).toInt();
                        if (!picked.remove(id)) picked.add(id);
                      }),
                      child: Stack(fit: StackFit.expand, children: [
                        ClipRRect(
                          borderRadius: BorderRadius.circular(14),
                          child: it['thumb'] is String
                              ? Image.file(File(it['thumb'] as String), fit: BoxFit.cover, gaplessPlayback: true)
                              : Container(color: P.chip, alignment: Alignment.center, child: Ico('gallery', size: 30, color: P.faint)),
                        ),
                        if (picked.contains((it['id'] as num).toInt())) ...[
                          DecoratedBox(
                              decoration: BoxDecoration(
                                  borderRadius: BorderRadius.circular(14),
                                  color: Colors.black.withValues(alpha: 0.35),
                                  border: Border.all(color: _accent, width: 3))),
                          Positioned(
                              top: 6,
                              right: 6,
                              child: Container(
                                  width: 24,
                                  height: 24,
                                  decoration: BoxDecoration(shape: BoxShape.circle, color: _accent),
                                  alignment: Alignment.center,
                                  child: const Ico('check', size: 16, color: _onAccent))),
                        ],
                      ]),
                    )),
                ],
              ),
              if (items.isNotEmpty)
                Padding(
                    padding: const EdgeInsets.only(top: 10),
                    child: Text(tr('Tap photos to pick them, then Remove to take them off Bib.', 'Puuduta fotosid, et need valida, siis „Eemalda“, et need Bibilt eemaldada.', 'Нажми на фото, чтобы выбрать, затем «Убрать», чтобы удалить их с Биба.'), style: TextStyle(fontSize: 12, color: P.faint))),
            ],
          ]);
        },
      ),
    );
  }
}

/// «Календарь»: the phone's calendar on Bib (BibCalendar.kt). The access, then which of the phone's calendars go.
class _CalendarPage extends StatefulWidget {
  const _CalendarPage({required this.host});
  final _HomePageState host;

  @override
  State<_CalendarPage> createState() => _CalendarPageState();
}

class _CalendarPageState extends State<_CalendarPage> {
  List<Map>? _cals;
  bool? _had;

  Future<void> _load() async {
    final r = await widget.host._call('calendars');
    if (mounted && r is List) setState(() => _cals = [for (final c in r) Map.from(c as Map)]);
  }

  Future<void> _set(Map c, bool on) async {
    setState(() => c['on'] = on);
    await widget.host._call('calendarSet', {'id': c['id'], 'on': on});
  }

  @override
  Widget build(BuildContext context) => Scaffold(
        appBar: AppBar(leading: const _Back(), title: Text(tr('Calendar', 'Kalender', 'Календарь'))),
        body: ListenableBuilder(
          listenable: widget.host.changes,
          builder: (ctx, _) {
            final ok = widget.host.st['calendar'] == true;
            if (ok && _had != true) _load(); // just allowed (or the first look): read the phone's calendars
            _had = ok;
            final dim = TextStyle(color: P.sub, height: 1.4);
            return ListView(padding: const EdgeInsets.fromLTRB(18, 8, 18, 32), children: [
              Text(
                  tr('Bib gets your events for last month, this month and next: a month on his screen, a day’s list, and the next event within the hour at the foot of his face. An event’s reminders show as a card on Bib. It works without the internet; Android only.',
                      'Bib saab sinu eelmise, selle ja järgmise kuu sündmused: kuu tema ekraanil, päeva nimekiri ja tunni jooksul algav sündmus tema näo all. Sündmuse meeldetuletused ilmuvad Bibil kaardina. Töötab ka ilma internetita; ainult Android.',
                      'Биб получает события прошлого, этого и следующего месяца: месяц на экране, список на день и ближайшее событие в течение часа под его лицом. Напоминания о событиях появляются на Бибе карточкой. Работает без интернета; только Android.'),
                  style: dim),
              const SizedBox(height: 16),
              if (!ok)
                _Need(
                    done: false,
                    title: tr('Calendar', 'Kalender', 'Календарь'),
                    note: tr('Read the phone’s events', 'Loe telefoni sündmusi', 'Читать события телефона'),
                    action: tr('Allow', 'Luba', 'Разрешить'),
                    onTap: () => widget.host._call('calendarPermission'))
              else if (_cals == null)
                const Center(child: Padding(padding: EdgeInsets.all(24), child: CircularProgressIndicator()))
              else if (_cals!.isEmpty)
                Text(tr('The phone has no calendars yet', 'Telefonis pole veel kalendreid', 'В телефоне пока нет календарей'), style: dim)
              else
                _Group(tr('Calendars sent to Bib', 'Bibile saadetavad kalendrid', 'Какие календари отправлять Бибу'), [
                  for (final c in _cals!)
                    SwitchListTile(
                      value: c['on'] == true,
                      onChanged: (v) => _set(c, v),
                      secondary: Container(width: 14, height: 14, decoration: BoxDecoration(color: Color(0xFF000000 | (c['color'] as int)), shape: BoxShape.circle)),
                      title: Text(c['name'] as String, style: TextStyle(color: P.text)),
                      subtitle: (c['account'] as String).isEmpty || c['account'] == c['name'] ? null : Text(c['account'] as String, style: TextStyle(color: P.sub, fontSize: 12)),
                    ),
                ]),
            ]);
          },
        ),
      );
}

class _QrPage extends StatelessWidget {
  const _QrPage({required this.host});
  final _HomePageState host;

  static List<List<String>> _codes(dynamic r) => [for (final c in r as List) [for (final s in c as List) s as String]];

  Future<void> _save(List<List<String>> codes) async {
    host.setState(() => host.st['qr'] = codes);
    await host._call('qrSave', {'codes': codes});
  }

  Future<void> _add(BuildContext context, List<List<String>> codes) async {
    final code = await showDialog<List<String>>(context: context, builder: (_) => const _QrDialog());
    if (code != null) await _save([...codes, code]);
  }

  @override
  Widget build(BuildContext context) => Scaffold(
        appBar: AppBar(leading: const _Back(), title: Text(tr('QR codes', 'QR-koodid', 'QR-коды'))),
        body: ListenableBuilder(
          listenable: host.changes,
          builder: (ctx, _) {
            final dim = TextStyle(color: P.sub, height: 1.4);
            final codes = host.st['qr'] == null ? null : _codes(host.st['qr']);
            return ListView(padding: const EdgeInsets.fromLTRB(18, 4, 18, 32), children: [
              Text(tr('Open “QR codes” on Bib and show it to another phone’s camera. Swipe sideways for the next code.', 'Ava Bibil „QR-koodid“ ja näita teise telefoni kaamerale. Järgmise koodi saab küljele tõmmates.', 'Открой на Бибе «QR-коды» и покажи камере другого телефона. Следующий код — свайпом в сторону.'), style: dim),
              const SizedBox(height: 14),
              if (codes == null)
                Text(
                  host._linked
                      ? tr('Reading the codes from Bib… If nothing appears, update Bib.', 'Loen koode Bibilt… Kui midagi ei ilmu, uuenda Bibi.', 'Читаю коды с Биба… Если ничего не появляется, обнови Биба.')
                      : tr('Appears when Bib is connected.', 'Ilmub, kui Bib on ühendatud.', 'Появится, когда Биб на связи.'),
                  style: dim,
                )
              else ...[
                for (final (i, c) in codes.indexed)
                  Row(children: [
                    Expanded(
                      child: Padding(
                        padding: const EdgeInsets.symmetric(vertical: 6),
                        child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                          Text(c[0], style: TextStyle(fontSize: 16, color: P.text)),
                          Text(c[1].startsWith('WIFI:') ? tr('Wi-Fi network', 'Wi-Fi võrk', 'Сеть Wi-Fi') : c[1].startsWith('MECARD:') ? tr('Contact', 'Kontakt', 'Контакт') : c[1],
                              maxLines: 1, overflow: TextOverflow.ellipsis, style: TextStyle(fontSize: 13, color: P.sub)),
                        ]),
                      ),
                    ),
                    IconButton(tooltip: tr('Remove', 'Eemalda', 'Убрать'), icon: Ico('trash', size: 20, color: P.sub), onPressed: () {
                      _save([...codes]..removeAt(i));
                      _undo(context, tr('“${c[0]}” removed', '„${c[0]}“ eemaldatud', '«${c[0]}» убран'), () => _save(codes));
                    }),
                  ]),
                const SizedBox(height: 10),
                if (codes.length < _qrMax)
                  FilledButton(onPressed: () => _add(ctx, codes), child: Text(tr('Add a code', 'Lisa kood', 'Добавить код')))
                else
                  Text(tr('Eight codes is the most.', 'Rohkem kui kaheksa koodi ei mahu.', 'Больше восьми кодов не помещается.'), style: dim),
              ],
            ]);
          },
        ),
      );
}

/// A new code: a link or any text, a Wi-Fi network, or a contact. Gives back [name, what the code says].
class _QrDialog extends StatefulWidget {
  const _QrDialog();

  @override
  State<_QrDialog> createState() => _QrDialogState();
}

class _QrDialogState extends State<_QrDialog> {
  String kind = 'link';
  final name = TextEditingController(), one = TextEditingController(), two = TextEditingController(), three = TextEditingController();
  String error = '';

  @override
  void dispose() {
    for (final c in [name, one, two, three]) {
      c.dispose();
    }
    super.dispose();
  }

  void _done() {
    String line(TextEditingController c) => c.text.replaceAll(RegExp(r'[\r\n]+'), ' ').trim();
    final a = line(one), b = two.text, c = line(three);
    final data = switch (kind) {
      'wifi' => a.isEmpty ? '' : (b.isEmpty ? 'WIFI:T:nopass;S:${_qrEscape(a)};;' : 'WIFI:T:WPA;S:${_qrEscape(a)};P:${_qrEscape(b)};;'),
      'contact' => a.isEmpty ? '' : 'MECARD:N:${_qrEscape(a)};${b.trim().isEmpty ? '' : 'TEL:${_qrEscape(b.trim())};'}${c.isEmpty ? '' : 'EMAIL:${_qrEscape(c)};'};',
      _ => a,
    };
    var title = line(name).replaceAll('|', ' ');
    if (title.isEmpty) title = kind == 'link' ? tr('Link', 'Link', 'Ссылка') : a;
    while (utf8.encode(title).length > _qrNameBytes) {
      title = title.substring(0, title.length - 1);
    }
    if (data.isEmpty) {
      setState(() => error = tr('Fill in the first field.', 'Täida esimene väli.', 'Заполни первое поле.'));
    } else if (utf8.encode(data).length > _qrDataBytes) {
      setState(() => error = tr('Too long for Bib’s screen. Shorten it.', 'Bibi ekraanile liiga pikk. Lühenda.', 'Слишком длинно для экрана Биба. Сократи.'));
    } else {
      Navigator.pop(context, [title, data]);
    }
  }

  Widget _field(TextEditingController c, String label, [TextInputType? type]) => TextField(
        controller: c,
        keyboardType: type,
        autocorrect: false,
        decoration: InputDecoration(labelText: label),
      );

  @override
  Widget build(BuildContext context) => AlertDialog(
        backgroundColor: P.card,
        title: Text(tr('New code', 'Uus kood', 'Новый код')),
        content: SingleChildScrollView(
          child: Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.stretch, children: [
            _Seg(
              options: [('link', tr('Link', 'Link', 'Ссылка')), ('wifi', 'Wi-Fi'), ('contact', tr('Contact', 'Kontakt', 'Контакт'))],
              value: kind,
              onPick: (v) => setState(() {
                kind = v;
                error = '';
                one.clear();
                two.clear();
                three.clear();
              }),
            ),
            _field(name, tr('Name on Bib', 'Nimi Bibil', 'Название на Бибе')),
            if (kind == 'link') _field(one, tr('Link or text', 'Link või tekst', 'Ссылка или текст'), TextInputType.url),
            if (kind == 'wifi') ...[
              _field(one, tr('Network name', 'Võrgu nimi', 'Имя сети')),
              _field(two, tr('Password (empty: open network)', 'Parool (tühi: avatud võrk)', 'Пароль (пусто: открытая сеть)')),
              Padding(
                padding: const EdgeInsets.only(top: 8),
                child: Text(tr('Anyone holding Bib can scan it and join.', 'Igaüks, kelle käes Bib on, saab selle skannida ja võrguga liituda.', 'Любой, у кого Биб в руках, сможет отсканировать и подключиться.'), style: TextStyle(fontSize: 12, color: P.faint)),
              ),
            ],
            if (kind == 'contact') ...[
              _field(one, tr('Full name', 'Täisnimi', 'Имя и фамилия'), TextInputType.name),
              _field(two, tr('Phone', 'Telefon', 'Телефон'), TextInputType.phone),
              _field(three, tr('Email', 'E-post', 'Почта'), TextInputType.emailAddress),
            ],
            if (error.isNotEmpty) Padding(padding: const EdgeInsets.only(top: 8), child: Text(error, style: TextStyle(color: P.accentText))),
          ]),
        ),
        actions: [
          TextButton(onPressed: () => Navigator.pop(context), child: Text(tr('Cancel', 'Katkesta', 'Отменить'))),
          FilledButton(onPressed: _done, child: Text(tr('Save', 'Salvesta', 'Сохранить'))),
        ],
      );
}

class _CityDialog extends StatefulWidget {
  const _CityDialog({required this.search});
  final Future<dynamic> Function(String) search;

  @override
  State<_CityDialog> createState() => _CityDialogState();
}

class _CityDialogState extends State<_CityDialog> {
  final field = TextEditingController();
  List<Map<String, dynamic>>? found;
  bool busy = false;
  String note = '';
  Timer? typing; // searches a moment after the last letter
  int asked = 0; // only the newest search's answer counts

  @override
  void dispose() {
    typing?.cancel();
    field.dispose();
    super.dispose();
  }

  void _typed(String text) {
    typing?.cancel();
    if (text.trim().length < 2) {
      asked++;
      setState(() {
        busy = false;
        found = null;
        note = '';
      });
      return;
    }
    typing = Timer(const Duration(milliseconds: 400), _go);
  }

  Future<void> _go() async {
    typing?.cancel();
    final q = field.text.trim();
    if (q.length < 2) return;
    final me = ++asked;
    setState(() => busy = true);
    final r = await widget.search(q);
    if (!mounted || me != asked) return;
    setState(() {
      busy = false;
      found = r is List ? r.map((e) => Map<String, dynamic>.from(e as Map)).toList() : null;
      note = r == null ? tr('That didn’t work: check the internet', 'Ei õnnestunud: kontrolli internetti', 'Не получилось: проверь интернет') : (found!.isEmpty ? tr('Nothing found', 'Midagi ei leitud', 'Ничего не нашлось') : '');
    });
  }

  @override
  Widget build(BuildContext context) => AlertDialog(
        title: Text(tr('Town for the weather', 'Ilma linn', 'Город для погоды')),
        content: SizedBox(
          width: 340,
          child: Column(mainAxisSize: MainAxisSize.min, children: [
            TextField(
              controller: field,
              autofocus: true,
              textInputAction: TextInputAction.search,
              onChanged: _typed,
              onSubmitted: (_) => _go(),
              decoration: InputDecoration(
                hintText: tr('For example, Tartu', 'Näiteks Tartu', 'Например, Тарту'),
                suffixIcon: IconButton(tooltip: tr('Search', 'Otsi', 'Найти'), icon: Ico('search', color: P.sub), onPressed: _go),
              ),
            ),
            const SizedBox(height: 8),
            if (busy) const LinearProgressIndicator(),
            if (note.isNotEmpty) Text(note, style: TextStyle(color: P.sub)),
            Flexible(
              child: ListView(shrinkWrap: true, children: [
                for (final c in found ?? const <Map<String, dynamic>>[])
                  ListTile(
                    contentPadding: EdgeInsets.zero,
                    title: Text(c['name'] as String),
                    subtitle: Text(c['region'] as String, style: TextStyle(color: P.sub)),
                    onTap: () => Navigator.pop(context, c),
                  ),
              ]),
            ),
          ]),
        ),
        actions: [TextButton(onPressed: () => Navigator.pop(context), child: Text(tr('Cancel', 'Loobu', 'Отмена')))],
      );
}

class _Section extends StatelessWidget {
  const _Section({required this.title, required this.children});
  final String title;
  final List<Widget> children;

  @override
  Widget build(BuildContext context) => Card(
        child: Padding(
          padding: const EdgeInsets.fromLTRB(18, 14, 18, 10),
          child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
            Text(title.toUpperCase(), style: TextStyle(color: P.sub, fontSize: 12, letterSpacing: 1.2)),
            const SizedBox(height: 6),
            ...children,
          ]),
        ),
      );
}

class _Need extends StatelessWidget {
  const _Need({required this.done, required this.title, required this.note, required this.action, required this.onTap});
  final bool done;
  final String title, note, action;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) => Padding(
        padding: const EdgeInsets.symmetric(vertical: 8),
        child: Row(children: [
          _Dot(done),
          const SizedBox(width: 14),
          Expanded(
            child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
              Text(title, style: TextStyle(fontSize: 15, color: P.text)),
              Text(note, style: TextStyle(color: P.sub, fontSize: 13)),
            ]),
          ),
          if (!done) ...[const SizedBox(width: 8), _SmallPill(action, onTap)],
        ]),
      );
}

/// The notes as the phone side gives them: [{name, items: [{id, text, done, kind}]}].
List<Map<String, dynamic>> _lists(dynamic r) => [
      if (r is List)
        for (final l in r)
          {
            'name': (l as Map)['name'] as String,
            'items': [for (final i in l['items'] as List) Map<String, dynamic>.from(i as Map)],
          },
    ];

/// «Заметки»: up to thirty notes, each a title and a text with boxes, bullets and numbers where wanted.
class _NotesPage extends StatelessWidget {
  const _NotesPage({required this.call, required this.items});
  final Future<dynamic> Function(String, [Map<String, dynamic>?]) call;
  final ValueNotifier<List<Map<String, dynamic>>> items;

  @override
  Widget build(BuildContext context) => ValueListenableBuilder<List<Map<String, dynamic>>>(
        valueListenable: items,
        builder: (context, notes, __) => Scaffold(
          appBar: AppBar(leading: const _Back(), title: Text(tr('Notes', 'Märkmed', 'Заметки'))),
          floatingActionButton: notes.length < 30
              ? FloatingActionButton.extended(
                  onPressed: () => _newNote(context, call, items), icon: const Ico('plus', size: 20), label: Text(tr('Note', 'Märge', 'Заметка')))
              : null,
          body: ListView(padding: const EdgeInsets.fromLTRB(16, 4, 16, 96), children: [
            if (notes.isEmpty)
              Padding(padding: const EdgeInsets.all(8), child: Text(tr('No notes yet.', 'Märkmeid veel pole.', 'Заметок пока нет.'), style: TextStyle(color: P.sub))),
            for (final (i, n) in notes.indexed)
              Padding(
                padding: const EdgeInsets.only(bottom: 10),
                child: Material(
                  color: P.card,
                  borderRadius: BorderRadius.circular(18),
                  child: InkWell(
                    borderRadius: BorderRadius.circular(18),
                    onTap: () => _openNote(context, call, items, i),
                    child: Padding(
                      padding: const EdgeInsets.fromLTRB(16, 14, 16, 14),
                      child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                        Text(_noteTitle(n), style: TextStyle(fontSize: 17, fontWeight: FontWeight.w600, color: P.text)),
                        const SizedBox(height: 4),
                        Text(_notePreview(n['items'] as List<Map<String, dynamic>>),
                            maxLines: 2, overflow: TextOverflow.ellipsis, style: TextStyle(fontSize: 14, color: P.sub)),
                      ]),
                    ),
                  ),
                ),
              ),
            Padding(
              padding: const EdgeInsets.fromLTRB(4, 8, 4, 0),
              child: Text(
                  tr('On Bib, tap a note\'s name to open it; tick the boxes there or here. Up to 30 notes of 5,000 letters each.',
                      'Bibil ava märge selle nimele vajutades; kaste saab märkida seal või siin. Kuni 30 märget, igaühes 5000 tähte.',
                      'На Бибе заметка открывается нажатием на её название; галочки ставятся и там, и здесь. До 30 заметок по 5000 знаков.'),
                  style: TextStyle(color: P.faint, fontSize: 12)),
            ),
          ]),
        ),
      );
}

/// How a note looks in a list: how much is ticked when it is all boxes, else how it starts.
String _notePreview(List<Map<String, dynamic>> lines) {
  if (lines.isEmpty) return tr('Empty', 'Tühi', 'Пусто');
  final boxes = lines.where((l) => l['kind'] == 'check').toList();
  if (boxes.length == lines.length) {
    final done = boxes.where((l) => l['done'] == true).length;
    return tr('$done of ${boxes.length} ticked', '${boxes.length}-st märgitud $done', 'Отмечено $done из ${boxes.length}');
  }
  return lines.map((l) => l['text'] as String).where((t) => t.isNotEmpty).join(' · ');
}

/// Asks nothing: a new note opens at once, the cursor in its title. Left empty, it goes.
Future<void> _newNote(BuildContext context, Future<dynamic> Function(String, [Map<String, dynamic>?]) call,
    ValueNotifier<List<Map<String, dynamic>>> items) async {
  final before = items.value.length;
  final r = await call('listNew');
  if (r is! List) return;
  items.value = _lists(r);
  if (items.value.length > before && context.mounted) _openNote(context, call, items, items.value.length - 1, fresh: true);
}

void _openNote(BuildContext context, Future<dynamic> Function(String, [Map<String, dynamic>?]) call,
        ValueNotifier<List<Map<String, dynamic>>> items, int index, {bool fresh = false}) =>
    Navigator.of(context).push(MaterialPageRoute(builder: (_) => _NoteEditor(call: call, items: items, index: index, fresh: fresh)));

String _noteTitle(Map<String, dynamic> n) =>
    (n['name'] as String).isEmpty ? tr('Untitled', 'Nimeta', 'Без названия') : n['name'] as String;

// A line's kind is the one character it starts with; it is drawn as a box, a dot or its number.
const _mBox = '\u2610', _mDone = '\u2611', _mDot = '\u2022', _mNum = '\uE000';
bool _isMark(String c) => c == _mBox || c == _mDone || c == _mDot || c == _mNum;

const _noteLetters = 5000; // a note
const _notesBytes = 96 * 1024, _notesLines = 1000; // all of them: what Bib keeps

int _letters(String text) => text.runes.where((r) => r != 0x2610 && r != 0x2611 && r != 0x2022 && r != 0xE000).length;

class _Bullet extends StatelessWidget {
  const _Bullet(this.size, this.color);
  final double size;
  final Color color;

  @override
  Widget build(BuildContext context) => Container(width: size, height: size, decoration: BoxDecoration(color: color, shape: BoxShape.circle));
}

/// The text as written, the marks at its lines' starts drawn; a tap on a box ticks it.
class _NoteController extends TextEditingController {
  void tick(int at) {
    if (at >= text.length) return;
    value = value.copyWith(text: text.replaceRange(at, at + 1, text[at] == _mBox ? _mDone : _mBox), composing: TextRange.empty);
  }

  @override
  TextSpan buildTextSpan({required BuildContext context, TextStyle? style, required bool withComposing}) {
    final spans = <InlineSpan>[];
    var at = 0, number = 0;
    final all = text.split('\n');
    for (final (i, line) in all.indexed) {
      var body = line;
      var done = false;
      final mark = line.isEmpty ? '' : line[0];
      number = mark == _mNum ? number + 1 : 0;
      if (_isMark(mark)) {
        done = mark == _mDone;
        body = line.substring(1);
        final here = at;
        spans.add(WidgetSpan(
          alignment: PlaceholderAlignment.middle,
          child: mark == _mBox || mark == _mDone
              ? GestureDetector(
                  behavior: HitTestBehavior.opaque,
                  onTap: () => tick(here),
                  child: Padding(padding: const EdgeInsets.only(right: 10, top: 2, bottom: 2), child: _Tick(done)))
              : SizedBox(
                  width: 32, // as wide as a box and its gap: the lines' texts start together
                  child: mark == _mDot
                      ? const Align(alignment: Alignment.centerLeft, heightFactor: 1, child: Padding(padding: EdgeInsets.fromLTRB(5, 6, 0, 6), child: _Bullet(12, _accent)))
                      : Text('$number.', style: style?.copyWith(color: _accent, fontWeight: FontWeight.w700))),
        ));
      }
      spans.add(TextSpan(
          text: i < all.length - 1 ? '$body\n' : body,
          style: done ? TextStyle(color: P.faint, decoration: TextDecoration.lineThrough) : null));
      at += line.length + 1;
    }
    return TextSpan(style: style, children: spans);
  }
}

/// Enter goes on with the line's kind (on an empty one: back to plain); nothing past what Bib keeps.
class _NoteRules extends TextInputFormatter {
  _NoteRules({required this.room, required this.onFull});
  final bool Function(String) room;
  final VoidCallback onFull;

  @override
  TextEditingValue formatEditUpdate(TextEditingValue oldValue, TextEditingValue newValue) {
    var v = newValue;
    final c = v.selection.baseOffset;
    if (c > 0 && v.text[c - 1] == '\n' && '\n'.allMatches(v.text).length == '\n'.allMatches(oldValue.text).length + 1) {
      final end = c - 1;
      final start = end == 0 ? 0 : v.text.lastIndexOf('\n', end - 1) + 1;
      final mark = start < end ? v.text[start] : '';
      if (_isMark(mark)) {
        if (end - start == 1) {
          v = TextEditingValue(text: v.text.replaceRange(start, c, ''), selection: TextSelection.collapsed(offset: start));
        } else {
          v = TextEditingValue(text: v.text.replaceRange(c, c, mark == _mDone ? _mBox : mark), selection: TextSelection.collapsed(offset: c + 1));
        }
      }
    }
    if (v.text.length > oldValue.text.length && !room(v.text)) {
      onFull();
      return oldValue;
    }
    return v;
  }
}

/// One note, like Samsung Notes: a title and a text; the bar below makes the lines under the cursor boxes, bullets or
/// numbers. Kept a few seconds after the typing stops, and on leaving; ticks made on Bib meanwhile show up.
class _NoteEditor extends StatefulWidget {
  const _NoteEditor({required this.call, required this.items, required this.index, required this.fresh});
  final Future<dynamic> Function(String, [Map<String, dynamic>?]) call;
  final ValueNotifier<List<Map<String, dynamic>>> items;
  final int index;
  final bool fresh;

  @override
  State<_NoteEditor> createState() => _NoteEditorState();
}

class _NoteEditorState extends State<_NoteEditor> {
  final name = TextEditingController();
  final body = _NoteController();
  final focus = FocusNode();
  var known = <Map<String, dynamic>>[]; // the lines as last kept, with their numbers: Bib's ticks name them
  Timer? later;
  String kept = ''; // title and text as last kept
  bool dirty = false, deleted = false;

  Map<String, dynamic>? get note => widget.index < widget.items.value.length ? widget.items.value[widget.index] : null;
  String get now => '${name.text}\n${body.text}';

  @override
  void initState() {
    super.initState();
    final n = note;
    name.text = n?['name'] as String? ?? '';
    known = (n?['items'] as List<Map<String, dynamic>>?) ?? [];
    body.text = [
      for (final l in known)
        '${switch (l['kind']) { 'check' => l['done'] == true ? _mDone : _mBox, 'bullet' => _mDot, 'number' => _mNum, _ => '' }}${l['text']}'
    ].join('\n');
    kept = now;
    name.addListener(_changed);
    body.addListener(_changed);
    widget.items.addListener(_ticks);
  }

  void _ticks() { // a box ticked on Bib
    final n = note;
    if (n == null) return;
    final lines = body.text.split('\n');
    var changed = false;
    for (final i in n['items'] as List<Map<String, dynamic>>) {
      final was = known.where((k) => k['id'] == i['id']).firstOrNull;
      if (i['kind'] != 'check' || was == null || was['done'] == i['done']) continue;
      final at = lines.indexOf('${was['done'] == true ? _mDone : _mBox}${i['text']}');
      if (at >= 0) {
        lines[at] = '${i['done'] == true ? _mDone : _mBox}${i['text']}';
        changed = true;
      }
    }
    if (!changed) return;
    known = n['items'] as List<Map<String, dynamic>>;
    body.value = body.value.copyWith(text: lines.join('\n'), composing: TextRange.empty);
  }

  void _changed() {
    if (now == kept) return; // only the cursor moved
    dirty = true;
    later?.cancel();
    later = Timer(const Duration(seconds: 3), _save); // all the notes go to Bib each time: not at every pause
  }

  /// The text as lines; a line that stayed as it was keeps its number.
  List<Map<String, dynamic>> _lines() {
    final old = [...known];
    final out = <Map<String, dynamic>>[];
    for (final line in body.text.split('\n')) {
      final mark = line.isEmpty ? '' : line[0];
      final kind = switch (mark) { _mBox || _mDone => 'check', _mDot => 'bullet', _mNum => 'number', _ => 'text' };
      final text = (kind == 'text' ? line : line.substring(1)).trimRight();
      if (kind != 'text' && text.isEmpty) continue; // being written
      final at = old.indexWhere((o) => o['kind'] == kind && o['text'] == text);
      out.add({'id': at < 0 ? 0 : old.removeAt(at)['id'], 'kind': kind, 'done': mark == _mDone, 'text': text});
    }
    while (out.isNotEmpty && out.last['kind'] == 'text' && out.last['text'] == '') {
      out.removeLast();
    }
    return out;
  }

  Future<void> _save() async {
    later?.cancel();
    if (!dirty || deleted || note == null) return;
    dirty = false;
    kept = now;
    final r = await widget.call('noteSet', {'list': widget.index, 'name': name.text, 'items': _lines()});
    if (r is! List) return;
    final fresh = _lists(r);
    if (widget.index < fresh.length) known = fresh[widget.index]['items'] as List<Map<String, dynamic>>;
    widget.items.value = fresh;
  }

  Future<void> _drop() async {
    deleted = true;
    later?.cancel();
    final r = await widget.call('listDelete', {'list': widget.index});
    if (r is List) widget.items.value = _lists(r);
  }

  @override
  void dispose() {
    widget.items.removeListener(_ticks);
    later?.cancel();
    if (!deleted && name.text.trim().isEmpty && _lines().isEmpty) {
      _drop();
    } else {
      _save();
    }
    name.dispose();
    body.dispose();
    focus.dispose();
    super.dispose();
  }

  bool _room(String text) {
    var bytes = 0, lines = 0;
    for (final (i, n) in widget.items.value.indexed) {
      if (i == widget.index) continue;
      for (final l in n['items'] as List<Map<String, dynamic>>) {
        bytes += utf8.encode(l['text'] as String).length + 1;
        lines++;
      }
    }
    return _letters(text) <= _noteLetters &&
        bytes + utf8.encode(text).length + 1 <= _notesBytes &&
        lines + '\n'.allMatches(text).length + 1 <= _notesLines;
  }

  void _full() => ScaffoldMessenger.of(context)
    ..hideCurrentSnackBar()
    ..showSnackBar(SnackBar(
        content: Text(tr('No more fits: 5,000 letters a note, and Bib’s memory for all notes.', 'Rohkem ei mahu: 5000 tähte märkmes ja Bibi mälu kõigile märkmetele.',
            'Больше не помещается: 5000 знаков в заметке и память Биба на все заметки.'))));

  /// The lines under the cursor (or the selection) become this kind; already so, plain again.
  void _mark(String mark) {
    var text = body.text;
    final sel = body.selection.isValid ? body.selection : TextSelection.collapsed(offset: text.length);
    final first = sel.start == 0 ? 0 : text.lastIndexOf('\n', sel.start - 1) + 1;
    final starts = [first];
    for (var i = text.indexOf('\n', first); i >= 0 && i < sel.end; i = text.indexOf('\n', i + 1)) {
      starts.add(i + 1);
    }
    bool has(int s) => s < text.length && (text[s] == mark || (mark == _mBox && text[s] == _mDone));
    final off = starts.every(has);
    var base = sel.baseOffset, extent = sel.extentOffset;
    for (final s in starts.reversed) {
      final marked = s < text.length && _isMark(text[s]);
      if (off) {
        text = text.replaceRange(s, s + 1, '');
        if (base > s) base--;
        if (extent > s) extent--;
      } else if (marked) {
        if (!has(s)) text = text.replaceRange(s, s + 1, mark);
      } else {
        text = text.replaceRange(s, s, mark);
        if (base >= s) base++;
        if (extent >= s) extent++;
      }
    }
    if (text.length > body.text.length && !_room(text)) return _full();
    body.value = TextEditingValue(text: text, selection: TextSelection(baseOffset: base, extentOffset: extent));
    focus.requestFocus();
  }

  void _clearTicked() {
    body.text = body.text.split('\n').where((l) => !l.startsWith(_mDone)).join('\n');
  }

  Future<void> _delete() async {
    final title = name.text.isEmpty ? tr('Untitled', 'Nimeta', 'Без названия') : name.text;
    final yes = await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: Text(tr('Delete “$title”?', 'Kustutada „$title“?', 'Удалить «$title»?')),
        content: Text(tr('The note will be gone here and on the keychain.', 'Märge kaob siit ja võtmehoidjalt.', 'Заметка пропадёт и здесь, и на брелоке.')),
        actions: [
          TextButton(onPressed: () => Navigator.pop(ctx, false), child: Text(tr('Cancel', 'Loobu', 'Отмена'))),
          FilledButton(onPressed: () => Navigator.pop(ctx, true), child: Text(tr('Delete', 'Kustuta', 'Удалить'))),
        ],
      ),
    );
    if (yes != true) return;
    await _drop();
    if (mounted) Navigator.of(context).pop();
  }

  Widget _tool(String tip, Widget icon, String mark) => Tooltip(
        message: tip,
        child: InkWell(
          borderRadius: BorderRadius.circular(12),
          onTap: () => _mark(mark),
          child: SizedBox(width: 56, height: 46, child: Center(child: icon)),
        ),
      );

  @override
  Widget build(BuildContext context) => Scaffold(
        appBar: AppBar(leading: const _Back(), actions: [
          ValueListenableBuilder<TextEditingValue>(
            valueListenable: body,
            builder: (_, v, __) => v.text.contains(_mDone)
                ? TextButton(onPressed: _clearTicked, child: Text(tr('Remove ticked', 'Eemalda märgitud', 'Убрать отмеченные')))
                : const SizedBox(),
          ),
          IconButton(tooltip: tr('Delete note', 'Kustuta märge', 'Удалить заметку'), icon: const Ico('trash'), onPressed: _delete),
        ]),
        body: Column(children: [
          Padding(
            padding: const EdgeInsets.fromLTRB(20, 0, 20, 8),
            child: TextField(
              controller: name,
              autofocus: widget.fresh,
              textCapitalization: TextCapitalization.sentences,
              textInputAction: TextInputAction.next,
              onSubmitted: (_) => focus.requestFocus(),
              inputFormatters: [LengthLimitingTextInputFormatter(40)],
              style: TextStyle(fontSize: 24, fontWeight: FontWeight.w700, color: P.text),
              decoration: InputDecoration.collapsed(hintText: tr('Title', 'Pealkiri', 'Название'), hintStyle: TextStyle(color: P.faint)),
            ),
          ),
          Expanded(
            child: TextField(
              controller: body,
              focusNode: focus,
              expands: true,
              maxLines: null,
              textAlignVertical: TextAlignVertical.top,
              keyboardType: TextInputType.multiline,
              textCapitalization: TextCapitalization.sentences,
              inputFormatters: [_NoteRules(room: _room, onFull: _full)],
              style: TextStyle(fontSize: 17, height: 1.5, color: P.text),
              decoration: InputDecoration(
                  filled: false,
                  border: InputBorder.none,
                  enabledBorder: InputBorder.none,
                  focusedBorder: InputBorder.none,
                  contentPadding: const EdgeInsets.fromLTRB(20, 6, 20, 24),
                  hintText: tr('Write here…', 'Kirjuta siia…', 'Пиши здесь…'),
                  hintStyle: TextStyle(color: P.faint)),
            ),
          ),
          Container(
            decoration: BoxDecoration(color: P.card, border: Border(top: BorderSide(color: P.line))),
            child: SafeArea(
              top: false,
              child: Padding(
                padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 4),
                child: Row(children: [
                  _tool(tr('Checkbox', 'Märkeruut', 'Галочка'), const _Tick(false), _mBox),
                  _tool(tr('Bullets', 'Täpid', 'Пункты'), _Bullet(12, P.text), _mDot),
                  _tool(tr('Numbered list', 'Nummerdatud loend', 'Нумерованный список'),
                      Text('1.', style: TextStyle(fontSize: 18, fontWeight: FontWeight.w700, color: P.text)), _mNum),
                  const Spacer(),
                  ValueListenableBuilder<TextEditingValue>(
                    valueListenable: body,
                    builder: (_, v, __) {
                      final n = _letters(v.text);
                      return Text('$n / $_noteLetters',
                          style: TextStyle(fontSize: 13, color: n > _noteLetters - 200 ? P.accentText : P.sub, fontFeatures: const [FontFeature.tabularFigures()]));
                    },
                  ),
                  const SizedBox(width: 12),
                ]),
              ),
            ),
          ),
        ]),
      );
}

/// One of a few, as equal tiles in rows of [cols]: the chosen one only changes colour, so nothing moves.
class _Pick extends StatelessWidget {
  const _Pick({required this.labels, required this.value, required this.onPick, this.cols = 2, this.notes});
  final List<String> labels;
  final int value; // -1: none of them
  final void Function(int) onPick;
  final int cols;
  final List<String>? notes; // a line under each label

  Widget _tile(int i) {
    final on = i == value;
    return Semantics(button: true, selected: on, child: Material(
      color: on ? P.accentSoft : P.chip,
      borderRadius: BorderRadius.circular(12),
      child: InkWell(
        borderRadius: BorderRadius.circular(12),
        onTap: () => onPick(i),
        child: Container(
          constraints: const BoxConstraints(minHeight: 46),
          padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 10),
          alignment: notes == null ? Alignment.center : Alignment.centerLeft,
          child: Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.start, children: [
            Text(labels[i],
                maxLines: 1,
                overflow: TextOverflow.ellipsis,
                style: TextStyle(fontSize: 15, fontWeight: FontWeight.w600, color: on ? P.accentText : P.text)),
            if (notes != null) ...[
              const SizedBox(height: 2),
              Text(notes![i], style: TextStyle(fontSize: 13, height: 1.3, color: on ? P.accentText : P.sub)),
            ],
          ]),
        ),
      ),
    ));
  }

  @override
  Widget build(BuildContext context) => Column(children: [
        for (var r = 0; r < labels.length; r += cols)
          Padding(
            padding: EdgeInsets.only(top: r == 0 ? 0 : 8),
            child: IntrinsicHeight(
              child: Row(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
                for (var c = 0; c < cols; c++) ...[
                  if (c > 0) const SizedBox(width: 8),
                  Expanded(child: r + c < labels.length ? _tile(r + c) : const SizedBox()),
                ],
              ]),
            ),
          ),
      ]);
}

/// «Будильник» (ui/alarm.h): [{on, hour, min, days, vol, tune, how, level, ramp, limit, name}], the set Bib keeps.
List<Map<String, dynamic>> _alarmList(dynamic r) => [if (r is List) for (final a in r) Map<String, dynamic>.from(a as Map)];

const _alarmMax = 8;
List<String> get _tunes => [tr('Bib', 'Bib', 'Биб'), tr('Bell', 'Kell', 'Звонок'), tr('Beeps', 'Piiksud', 'Пик-пик'), tr('Phone', 'Telefon', 'Телефон'), tr('Marimba', 'Marimba', 'Маримба'), tr('Siren', 'Sireen', 'Тревога')];
List<String> get _days => [tr('Mon', 'E', 'Пн'), tr('Tue', 'T', 'Вт'), tr('Wed', 'K', 'Ср'), tr('Thu', 'N', 'Чт'), tr('Fri', 'R', 'Пт'), tr('Sat', 'L', 'Сб'), tr('Sun', 'P', 'Вс')];
List<String> get _howShort => [tr('button', 'nupp', 'кнопкой'), tr('maze', 'labürint', 'лабиринт'), tr('sums', 'arvutused', 'примеры')];

String _hm(Map a) => '${a['hour'].toString().padLeft(2, '0')}:${a['min'].toString().padLeft(2, '0')}';

String _daysText(int days) => switch (days) {
      0 => tr('once', 'üks kord', 'один раз'),
      0x7F => tr('every day', 'iga päev', 'каждый день'),
      0x1F => tr('weekdays', 'tööpäeviti', 'по будням'),
      0x60 => tr('weekends', 'nädalavahetusel', 'по выходным'),
      _ => [for (var i = 0; i < 7; i++) if ((days >> i) & 1 == 1) _days[i].toLowerCase()].join(', '),
    };

/// When the first of these rings next (days: bit 0 Monday; 0 once, the next time that clock time comes).
DateTime? _nextRing(List<Map<String, dynamic>> all) {
  final now = DateTime.now();
  DateTime? best;
  for (final a in all) {
    if (a['on'] != true) continue;
    final days = a['days'] as int;
    for (var k = 0; k < 8; k++) {
      final d = DateTime(now.year, now.month, now.day + k, a['hour'] as int, a['min'] as int);
      if (!d.isAfter(now) || (days != 0 && (days >> (d.weekday - 1)) & 1 == 0)) continue;
      if (best == null || d.isBefore(best)) best = d;
      break;
    }
  }
  return best;
}

String _inText(DateTime t) {
  final m = (t.difference(DateTime.now()).inSeconds + 59) ~/ 60;
  return m >= 60 ? tr('in ${m ~/ 60} h ${m % 60} min', '${m ~/ 60} t ${m % 60} min pärast', 'через ${m ~/ 60} ч ${m % 60} мин') : tr('in $m min', '$m min pärast', 'через $m мин');
}

/// One alarm: the time, the days, the tune and how loud, how it is switched off. The whole set goes to Bib on «Сохранить».
class _AlarmPage extends StatefulWidget {
  const _AlarmPage({required this.call, required this.alarms, required this.index, required this.linked});
  final Future<dynamic> Function(String, [Map<String, dynamic>?]) call;
  final ValueNotifier<List<Map<String, dynamic>>> alarms;
  final int index; // -1: a new one
  final bool linked;

  @override
  State<_AlarmPage> createState() => _AlarmPageState();
}

class _AlarmPageState extends State<_AlarmPage> {
  late final Map<String, dynamic> a, was;
  late final TextEditingController name;

  bool get _old => widget.index >= 0 && widget.index < widget.alarms.value.length;

  @override
  void initState() {
    super.initState();
    a = _old
        ? Map<String, dynamic>.from(widget.alarms.value[widget.index])
        : {'on': true, 'hour': 7, 'min': 0, 'days': 0x1F, 'vol': 3, 'tune': 0, 'how': 0, 'level': 1, 'ramp': true, 'limit': 10, 'name': ''};
    was = Map<String, dynamic>.from(a);
    name = TextEditingController(text: a['name'] as String? ?? '');
  }

  bool get _edited => !mapEquals(a, was) || name.text.trim() != (was['name'] as String? ?? '').trim();

  /// Going back with changes not saved: save them, or leave them.
  Future<void> _leaving() async {
    final save = await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: Text(tr('Changes not saved', 'Muudatused on salvestamata', 'Изменения не сохранены')),
        content: Text(tr('Save the alarm?', 'Salvestada äratus?', 'Сохранить будильник?')),
        actions: [
          Row(children: [
            Expanded(child: OutlinedButton(onPressed: () => Navigator.pop(ctx, false), child: Text(tr('Don’t save', 'Ära salvesta', 'Не сохранять'), maxLines: 1))),
            const SizedBox(width: 10),
            Expanded(child: FilledButton(onPressed: () => Navigator.pop(ctx, true), child: Text(tr('Save', 'Salvesta', 'Сохранить'), maxLines: 1))),
          ]),
        ],
      ),
    );
    if (!mounted || save == null) return;
    if (save) {
      await _save();
    } else {
      Navigator.pop(context);
    }
  }

  @override
  void dispose() {
    name.dispose();
    super.dispose();
  }

  Future<void> _store(List<Map<String, dynamic>> list) async {
    widget.alarms.value = list;
    final r = await widget.call('alarmsSave', {'alarms': list});
    if (r is List) widget.alarms.value = _alarmList(r);
  }

  Future<void> _save() async {
    final list = [...widget.alarms.value];
    final one = {...a, 'on': true, 'name': name.text.trim()};
    if (_old) {
      list[widget.index] = one;
    } else {
      list.add(one);
    }
    await _store(list);
    if (mounted) Navigator.pop(context);
  }

  Future<void> _delete() async {
    final all = widget.alarms.value;
    await _store([for (final (i, b) in all.indexed) if (i != widget.index) b]);
    if (!mounted) return;
    _undo(context, tr('Alarm removed', 'Äratus eemaldatud', 'Будильник удалён'), () => _store(all));
    Navigator.pop(context);
  }

  Future<void> _time() async {
    final t = await showTimePicker(
      context: context,
      initialTime: TimeOfDay(hour: a['hour'] as int, minute: a['min'] as int),
      initialEntryMode: TimePickerEntryMode.dialOnly,
      builder: (ctx, child) => MediaQuery(data: MediaQuery.of(ctx).copyWith(alwaysUse24HourFormat: true), child: child!),
    );
    if (t != null) setState(() => a..['hour'] = t.hour..['min'] = t.minute);
  }

  Widget _box(List<Widget> children) => Padding(
      padding: const EdgeInsets.fromLTRB(16, 12, 16, 14),
      child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: children));

  @override
  Widget build(BuildContext context) {
    final days = a['days'] as int, how = a['how'] as int, level = a['level'] as int;
    final next = _nextRing([{...a, 'on': true}]);
    final howNote = [
      tr('Top button switches off, bottom snoozes 5 minutes, three times at most', 'Ülemine nupp lülitab välja, alumine lükkab 5 minutit edasi, kuni kolm korda', 'Верхняя кнопка выключает, нижняя откладывает на 5 минут, не больше трёх раз'),
      tr('Tilt Bib until the ball rolls to the dot. Buttons won’t help', 'Kalluta Bibi, kuni pall veereb täpini. Nupud ei aita', 'Наклоняй Биба, пока шарик не докатится до точки. Кнопки не помогут'),
      tr('Pick the right answer of four. A mistake brings a new sum and the count starts over', 'Vali neljast õige vastus. Vea korral tuleb uus tehe ja lugemine algab otsast', 'Верный ответ из четырёх. Ошибка — новый пример, и счёт сначала'),
    ];
    final shortcuts = [(tr('Once', 'Üks kord', 'Один раз'), 0), (tr('Weekdays', 'Tööpäevad', 'Будни'), 0x1F), (tr('Weekend', 'Nädalavahetus', 'Выходные'), 0x60), (tr('Every day', 'Iga päev', 'Каждый день'), 0x7F)];
    final levelNote = how == 1
        ? [tr('Maze 5 × 5', 'Labürint 5 × 5', 'Лабиринт 5 × 5'), tr('Maze 7 × 7', 'Labürint 7 × 7', 'Лабиринт 7 × 7'), tr('Maze 9 × 9', 'Labürint 9 × 9', 'Лабиринт 9 × 9')][level]
        : [tr('Addition, one sum', 'Liitmine, üks tehe', 'Сложение, один пример'), tr('Multiplication, two in a row', 'Korrutamine, kaks järjest', 'Умножение, два подряд'), tr('Multiplication and addition, three in a row', 'Korrutamine ja liitmine, kolm järjest', 'Умножение и сложение, три подряд')][level];
    return PopScope(
      canPop: !_edited,
      onPopInvokedWithResult: (popped, _) {
        if (!popped) _leaving();
      },
      child: Scaffold(
        appBar: AppBar(leading: const _Back(), title: Text(_old ? tr('Alarm', 'Äratus', 'Будильник') : tr('New alarm', 'Uus äratus', 'Новый будильник')), actions: [
          if (_old) IconButton(tooltip: tr('Delete', 'Kustuta', 'Удалить'), icon: const Ico('trash'), onPressed: _delete),
        ]),
        body: ListView(padding: const EdgeInsets.fromLTRB(16, 0, 16, 28), children: [
          TextField(
            controller: name,
            maxLength: 20,
            textCapitalization: TextCapitalization.sentences,
            onChanged: (_) => setState(() {}),
            style: TextStyle(fontSize: 18, fontWeight: FontWeight.w600, color: P.text),
            decoration: InputDecoration(
              hintText: tr('Alarm name', 'Äratuse nimi', 'Название будильника'),
              counterText: '',
              prefixIcon: Padding(padding: const EdgeInsets.all(12), child: Ico('edit', size: 20, color: P.sub)),
            ),
          ),
          const SizedBox(height: 8),
          Center(
            child: InkWell(
              onTap: _time,
              borderRadius: BorderRadius.circular(20),
              child: Padding(
                padding: const EdgeInsets.symmetric(horizontal: 20, vertical: 6),
                child: Text(_hm(a), style: TextStyle(fontSize: 72, fontWeight: FontWeight.w600, letterSpacing: -2, color: P.text)),
              ),
            ),
          ),
          if (next != null) Center(child: Text(tr('Rings ${_inText(next)}', 'Heliseb ${_inText(next)}', 'Зазвонит ${_inText(next)}'), style: TextStyle(fontSize: 14, color: P.sub))),
          const SizedBox(height: 20),
          _Group(tr('Days', 'Päevad', 'Дни'), [
            _box([
              Row(children: [
                for (var i = 0; i < 7; i++)
                  Expanded(child: _Roomy(
                    selected: (days >> i) & 1 == 1,
                    onTap: () => setState(() => a['days'] = days ^ (1 << i)),
                    child: Material(
                    color: (days >> i) & 1 == 1 ? P.accentSoft : P.chip,
                    shape: const CircleBorder(),
                    child: InkWell(
                      customBorder: const CircleBorder(),
                      onTap: () => setState(() => a['days'] = days ^ (1 << i)),
                      child: SizedBox.square(
                        dimension: 40,
                        child: Center(
                            child: Text(_days[i],
                                style: TextStyle(
                                    fontSize: 14,
                                    fontWeight: FontWeight.w600,
                                    color: (days >> i) & 1 == 1 ? P.accentText : P.sub))),
                      ),
                    ),
                  ))),
              ]),
              const SizedBox(height: 8),
              _Pick(
                  labels: [for (final (l, _) in shortcuts) l],
                  value: shortcuts.indexWhere((x) => x.$2 == days),
                  onPick: (i) => setState(() => a['days'] = shortcuts[i].$2)),
            ]),
          ]),
          _Group(tr('Sound', 'Helin', 'Мелодия'), [
            _box([
              _Pick(labels: _tunes, value: a['tune'] as int, onPick: (i) => setState(() => a['tune'] = i)),
              const SizedBox(height: 6),
              Row(children: [
                Ico('volume', size: 22, color: P.sub),
                Expanded(
                  child: Semantics(label: tr('Volume', 'Helitugevus', 'Громкость'), child: Slider(
                      value: (a['vol'] as int).toDouble(),
                      min: 1,
                      max: 5,
                      divisions: 4,
                      onChanged: (v) => setState(() => a['vol'] = v.round()))),
                ),
                IconButton(
                  tooltip: tr('Listen on Bib', 'Kuula Bibil', 'Послушать на Бибе'),
                  icon: Ico('play', color: widget.linked ? P.text : P.faint),
                  onPressed: widget.linked ? () => widget.call('alarmTest', {'tune': a['tune'], 'vol': a['vol']}) : null,
                ),
              ]),
              MergeSemantics(child: Row(children: [
                Expanded(
                  child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                    Text(tr('Gently', 'Sujuvalt', 'Плавно'), style: TextStyle(fontSize: 16, color: P.text)),
                    Text(tr('Quiet at first, full strength in 30 seconds', 'Alguses vaikselt, täisvõimsus 30 sekundiga', 'Тихо в начале, в полную силу за 30 секунд'), style: TextStyle(fontSize: 13, color: P.sub)),
                  ]),
                ),
                Switch(value: a['ramp'] == true, onChanged: (v) => setState(() => a['ramp'] = v)),
              ])),
            ]),
          ]),
          _Group(tr('How to switch off', 'Kuidas välja lülitada', 'Как выключить'), [
            _box([
              _Pick(
                  labels: [tr('Button', 'Nupp', 'Кнопкой'), tr('Maze', 'Labürint', 'Лабиринт'), tr('Sums', 'Arvutused', 'Примеры')],
                  notes: howNote,
                  cols: 1,
                  value: how,
                  onPick: (i) => setState(() => a['how'] = i)),
              if (how != 0) ...[
                const SizedBox(height: 14),
                _Pick(labels: [tr('Easy', 'Lihtne', 'Легко'), tr('Medium', 'Keskmine', 'Средне'), tr('Hard', 'Raske', 'Сложно')], cols: 3, value: level, onPick: (i) => setState(() => a['level'] = i)),
                const SizedBox(height: 6),
                Text(levelNote, style: TextStyle(fontSize: 13, color: P.sub)),
              ],
              const SizedBox(height: 14),
              Text(tr('Gives up after ${a['limit']} min', 'Annab alla ${a['limit']} min pärast', 'Сдастся через ${a['limit']} мин'), style: TextStyle(fontSize: 16, color: P.text)),
              Slider(
                  value: (a['limit'] as int).toDouble(),
                  min: 1,
                  max: 30,
                  divisions: 29,
                  onChanged: (v) => setState(() => a['limit'] = v.round())),
              Text(tr('It gets louder until you switch it off. Holding the bottom button for 10 seconds stops any alarm.', 'Kuni välja lülitad, heliseb aina valjemini. Alumise nupu 10 sekundit all hoidmine peatab iga äratuse.', 'Пока не выключишь, звенит всё громче. Нижняя кнопка, зажатая 10 секунд, выключает любой будильник.'),
                  style: TextStyle(fontSize: 12, height: 1.35, color: P.faint)),
            ]),
          ]),
          FilledButton(onPressed: _save, child: Text(tr('Save', 'Salvesta', 'Сохранить'))),
          if (!widget.linked)
            Padding(
              padding: const EdgeInsets.only(top: 12),
              child: Text(tr('Bib is not connected: the alarm goes to it as soon as it shows up.', 'Bib pole praegu ühendatud: äratus jõuab temani kohe, kui ta ilmub.', 'Биб сейчас не на связи: будильник уйдёт к нему, как только он появится.'),
                  textAlign: TextAlign.center, style: TextStyle(fontSize: 13, color: P.sub)),
            ),
        ]),
      ),
    );
  }
}

class _NameDialog extends StatefulWidget {
  const _NameDialog({required this.title, required this.name});
  final String title, name;

  @override
  State<_NameDialog> createState() => _NameDialogState();
}

class _NameDialogState extends State<_NameDialog> {
  late final field = TextEditingController(text: widget.name);

  @override
  void dispose() {
    field.dispose();
    super.dispose();
  }

  void _done() {
    final name = field.text.trim();
    if (name.isNotEmpty) Navigator.pop(context, name);
  }

  @override
  Widget build(BuildContext context) => AlertDialog(
        title: Text(widget.title),
        content: TextField(
          controller: field,
          autofocus: true,
          maxLength: 19,
          textCapitalization: TextCapitalization.sentences,
          decoration: InputDecoration(hintText: tr('Shopping, to-dos…', 'Ostud, tegemised…', 'Покупки, дела…')),
          onSubmitted: (_) => _done(),
        ),
        actions: [
          TextButton(onPressed: () => Navigator.pop(context), child: Text(tr('Cancel', 'Loobu', 'Отмена'))),
          FilledButton(onPressed: _done, child: Text(tr('Done', 'Valmis', 'Готово'))),
        ],
      );
}

/// Whose notifications reach Bib: a switch per app, the ones that have notified on top.
/// The picker's groups, in this order (BibNotifications.category names them; the last takes the rest).
const _categories = [
  'Общение', 'Соцсети', 'Деньги', 'Покупки и доставка', 'Музыка и видео', 'Карты и поездки', 'Работа и учёба', 'Игры', 'Другое'
];

String _categoryName(String id) => switch (id) {
      'Общение' => tr('Chat', 'Suhtlus', id),
      'Соцсети' => tr('Social', 'Sotsiaalmeedia', id),
      'Деньги' => tr('Money', 'Raha', id),
      'Покупки и доставка' => tr('Shopping and delivery', 'Ostud ja kohaletoimetus', id),
      'Музыка и видео' => tr('Music and video', 'Muusika ja video', id),
      'Карты и поездки' => tr('Maps and travel', 'Kaardid ja reisid', id),
      'Работа и учёба' => tr('Work and study', 'Töö ja õpingud', id),
      'Игры' => tr('Games', 'Mängud', id),
      _ => tr('Other', 'Muu', id),
    };

class _AppsPage extends StatefulWidget {
  const _AppsPage({required this.call});
  final Future<dynamic> Function(String, [Map<String, dynamic>?]) call;

  @override
  State<_AppsPage> createState() => _AppsPageState();
}

class _AppsPageState extends State<_AppsPage> {
  List<Map<String, dynamic>>? apps;
  String filter = '';

  @override
  void initState() {
    super.initState();
    widget.call('apps').then((r) {
      if (mounted) setState(() => apps = r is List ? r.map((e) => Map<String, dynamic>.from(e as Map)).toList() : []);
    });
  }

  Widget _row(Map<String, dynamic> a) => SwitchListTile(
        value: a['on'] == true,
        secondary: a['icon'] is Uint8List
            ? Image.memory(a['icon'] as Uint8List, width: 40, height: 40, gaplessPlayback: true)
            : Ico('apps', size: 40, color: P.faint),
        title: Text(a['name'] as String),
        subtitle: a['seen'] == true
            ? Text(tr('has sent notifications', 'on saatnud teavitusi', 'присылало уведомления'), style: TextStyle(color: P.faint, fontSize: 12))
            : null,
        onChanged: (v) {
          setState(() => a['on'] = v);
          widget.call('muteApp', {'pkg': a['pkg'], 'off': !v});
        },
      );

  @override
  Widget build(BuildContext context) {
    final all = apps;
    final q = filter.trim().toLowerCase();
    final shown = all == null ? <Map<String, dynamic>>[] : all.where((a) => (a['name'] as String).toLowerCase().contains(q)).toList();
    // by category; inside one, the apps that have notified come first (the native side sorts them so)
    final groups = {
      for (final c in _categories) c: shown.where((a) => (a['category'] ?? _categories.last) == c).toList(),
    };
    Widget head(String t) => Padding(
          padding: const EdgeInsets.fromLTRB(16, 16, 16, 4),
          child: Text(t.toUpperCase(), style: TextStyle(color: P.sub, fontSize: 12, letterSpacing: 1.2)),
        );
    return Scaffold(
      appBar: AppBar(leading: const _Back(), title: Text(tr('Which apps', 'Millised äpid', 'Какие приложения'))),
      body: all == null
          ? const Center(child: CircularProgressIndicator())
          : Column(children: [
              Padding(
                padding: const EdgeInsets.symmetric(horizontal: 16),
                child: TextField(
                  decoration: InputDecoration(hintText: tr('Search', 'Otsi', 'Поиск'), prefixIcon: Padding(padding: const EdgeInsets.all(12), child: Ico('search', size: 20, color: P.sub))),
                  onChanged: (v) => setState(() => filter = v),
                ),
              ),
              Expanded(
                child: ListView(children: [
                  for (final g in groups.entries)
                    if (g.value.isNotEmpty) ...[head('${_categoryName(g.key)} · ${g.value.length}'), ...g.value.map(_row)],
                  if (shown.isEmpty) Padding(padding: EdgeInsets.all(16), child: Text(tr('Nothing found', 'Midagi ei leitud', 'Ничего не нашлось'))),
                ]),
              ),
            ]),
    );
  }
}

/// One start of the keychain (a restart, an update) and how its battery went.
class _Start {
  final rows = <List<int>>[];
  int onBattery = 0, drop = 0, lit = 0, eco = 0;
  int? from, to; // the charge when it was first and last off the cable

  double get hours => onBattery / 60;
  double? get rate => onBattery >= 30 && drop > 0 ? drop / hours : null; // %/h
}

/// Rows (seq, uptime s, mV, %, flags: 1 charging 2 USB 4 eco, lit %) into starts, newest last.
List<_Start> _starts(List<List<int>> rows) {
  final out = <_Start>[];
  List<int>? prev, stretch; // the last row, and the first row of this run off the cable
  void close(_Start s, List<int>? last) {
    if (stretch != null && last != null) s.drop += max(0, stretch![3] - last[3]);
    stretch = null;
  }

  for (final r in rows) {
    if (prev == null || r[0] != prev[0] + 1 || r[1] < prev[1]) {
      if (out.isNotEmpty) close(out.last, prev);
      out.add(_Start());
    }
    final s = out.last..rows.add(r);
    final plugged = r[4] & 3 != 0;
    if (plugged) {
      close(s, prev);
    } else {
      stretch ??= r;
      s.onBattery++;
      s.lit += r[5];
      if (r[4] & 4 != 0) s.eco++;
      s.from ??= r[3];
      s.to = r[3];
    }
    prev = r;
  }
  if (out.isNotEmpty) close(out.last, prev);
  return out;
}

String _duration(int minutes) => minutes >= 60 ? tr('${minutes ~/ 60} h ${minutes % 60} min', '${minutes ~/ 60} t ${minutes % 60} min', '${minutes ~/ 60} ч ${minutes % 60} мин') : tr('$minutes min', '$minutes min', '$minutes мин');

/// "≈ 14 ч", or in days from two days up.
String _span(double hours) => hours >= 48 ? tr('≈ ${(hours / 24).round()} d', '≈ ${(hours / 24).round()} päeva', '≈ ${(hours / 24).round()} дн.') : tr('≈ ${max(1, hours.round())} h', '≈ ${max(1, hours.round())} t', '≈ ${max(1, hours.round())} ч');

/// The keychain's battery: how much is left, how long a charge lasts, a chart; the log's details are folded away.
class _BatteryPage extends StatefulWidget {
  const _BatteryPage({required this.host});
  final _HomePageState host;

  @override
  State<_BatteryPage> createState() => _BatteryPageState();
}

class _BatteryPageState extends State<_BatteryPage> {
  List<List<int>>? rows;
  bool failed = false;

  _HomePageState get h => widget.host;

  @override
  void initState() {
    super.initState();
    _load();
  }

  Future<void> _load() async {
    setState(() {
      rows = null;
      failed = false;
    });
    final r = await h._call('batteryLog');
    if (!mounted) return;
    setState(() {
      if (r is List) {
        rows = [for (final e in r) (e as List).map((v) => (v as num).toInt()).toList()];
      } else {
        failed = true;
      }
    });
  }

  @override
  Widget build(BuildContext context) => Scaffold(
        appBar: AppBar(leading: const _Back(), title: Text(tr('Battery', 'Aku', 'Батарея')), actions: [
          IconButton(tooltip: tr('Refresh', 'Värskenda', 'Обновить'), icon: const Ico('refresh'), onPressed: rows == null && !failed ? null : _load),
        ]),
        body: ListenableBuilder(listenable: h.changes, builder: (_, __) => _body()),
      );

  Widget _body() {
    final all = rows;
    final pct = h._pct;
    final charging = h.st['bibCharging'] == true;
    final starts = all == null ? <_Start>[] : _starts(all);
    final rate = starts.map((s) => s.rate).whereType<double>().lastOrNull;
    return ListView(padding: const EdgeInsets.all(18), children: [
      Card(
        child: Padding(
          padding: const EdgeInsets.all(18),
          child: Row(children: [
            Text(pct >= 0 ? '$pct%' : '—', style: const TextStyle(fontSize: 56, fontWeight: FontWeight.w700)),
            const SizedBox(width: 16),
            Expanded(
              child: Text(!h._linked ? tr('Shown when Bib is connected', 'Näitan, kui Bib on ühendatud', 'Покажу, когда Биб на связи') : (charging ? tr('Charging', 'Laeb', 'Заряжается') : tr('Running on battery', 'Töötab akul', 'Работает от батареи')),
                  style: TextStyle(fontSize: 16, color: P.sub)),
            ),
          ]),
        ),
      ),
      if (failed)
        Padding(padding: EdgeInsets.all(18), child: Text(tr('Couldn’t read the log: is Bib connected?', 'Andmeid ei õnnestunud lugeda: kas Bib on ühendatud?', 'Не получилось прочитать записи: Биб на связи?')))
      else if (all == null)
        Padding(
          padding: EdgeInsets.all(24),
          child: Column(children: [CircularProgressIndicator(), SizedBox(height: 12), Text(tr('Reading the log from Bib…', 'Loen andmeid Bibilt…', 'Читаю записи с Биба…'), style: TextStyle(color: P.sub))]),
        )
      else if (all.isEmpty)
        Padding(padding: EdgeInsets.all(18), child: Text(tr('No records yet: Bib writes one a minute.', 'Andmeid veel pole: Bib kirjutab ühe minutis.', 'Записей пока нет: Биб пишет по одной в минуту.')))
      else ...[
        _Section(title: tr('A charge lasts', 'Laeng kestab', 'Заряда хватает на'), children: [
          if (rate == null)
            Text(tr('Not enough data yet: carry Bib for a few hours off the charger.', 'Andmeid on veel vähe: kanna Bibi paar tundi ilma laadijata.', 'Пока мало данных: поноси Биба несколько часов без зарядки.'), style: TextStyle(color: P.sub))
          else ...[
            Text(_span(100 / rate), style: const TextStyle(fontSize: 34, fontWeight: FontWeight.w700)),
            if (!charging && pct >= 0) Text(tr('${_span(pct / rate)} left now', 'Praegu on jäänud ${_span(pct / rate)}', 'Сейчас осталось ${_span(pct / rate)}'), style: TextStyle(color: P.sub)),
            const SizedBox(height: 4),
            Text(tr('Estimated from how Bib drained in the last hours.', 'Arvutan selle järgi, kuidas Bib viimastel tundidel tühjenes.', 'Считаю по тому, как Биб разряжался в последние часы.'), style: TextStyle(color: P.faint, fontSize: 12)),
          ],
        ]),
        _Section(title: tr('Charge', 'Laetus', 'Заряд'), children: [
          SizedBox(height: 150, child: CustomPaint(painter: _ChargePainter(all), size: Size.infinite)),
          Padding(
            padding: EdgeInsets.only(top: 6),
            child: Text(tr('Orange line: Bib running, green: on the charger.', 'Oranž joon: Bib töötab, roheline: laadimisel.', 'Оранжевая линия — Биб работает, зелёная — на зарядке.'), style: TextStyle(color: P.faint, fontSize: 12)),
          ),
        ]),
        Theme(
          data: Theme.of(context).copyWith(dividerColor: Colors.transparent),
          child: ExpansionTile(
            tilePadding: EdgeInsets.zero,
            title: Text(tr('Details', 'Lähemalt', 'Подробнее'), style: TextStyle(color: P.sub)),
            children: [
              // the latest, and the others long enough off the cable to say something (restarts leave short ones)
              for (final (i, s) in starts.indexed.toList().reversed)
                if (i == starts.length - 1 || s.onBattery >= 15) _startCard(s, i == starts.length - 1),
            ],
          ),
        ),
      ],
    ]);
  }

  Widget _startCard(_Start s, bool latest) {
    final rate = s.rate;
    final litPct = s.onBattery == 0 ? 0 : s.lit ~/ s.onBattery;
    final eco = s.onBattery == 0 ? 0 : s.eco * 100 ~/ s.onBattery;
    return _Section(title: latest ? tr('Since the last power-on', 'Alates viimasest sisselülitamisest', 'С последнего включения') : tr('Earlier', 'Varem', 'Раньше'), children: [
      if (s.onBattery == 0)
        Text(tr('On the charger all the time.', 'Kogu aeg laadijal.', 'Всё время на зарядке.'), style: TextStyle(color: P.sub))
      else ...[
        Text(rate == null ? tr('${_duration(s.onBattery)} off the charger: too little to judge', '${_duration(s.onBattery)} ilma laadijata: hinnanguks vähe', '${_duration(s.onBattery)} без зарядки: мало, чтобы судить') : tr('≈ ${rate.toStringAsFixed(1)} % an hour', '≈ ${rate.toStringAsFixed(1)} % tunnis', '≈ ${rate.toStringAsFixed(1)} % в час'),
            style: const TextStyle(fontSize: 16)),
        const SizedBox(height: 4),
        Text(tr('${_duration(s.onBattery)} off the charger, ${s.from} → ${s.to} %. The screen was lit $litPct % of the time; power saving ${eco >= 50 ? 'on' : 'off'}.', '${_duration(s.onBattery)} ilma laadijata, ${s.from} → ${s.to} %. Ekraan põles $litPct % ajast; energiasääst ${eco >= 50 ? 'sees' : 'väljas'}.', '${_duration(s.onBattery)} без зарядки, ${s.from} → ${s.to} %. Экран горел $litPct % времени; '
            'энергосбережение ${eco >= 50 ? 'вкл' : 'выкл'}.'), style: TextStyle(color: P.sub, fontSize: 13)),
      ],
    ]);
  }
}

class _ChargePainter extends CustomPainter {
  _ChargePainter(this.rows);
  final List<List<int>> rows;

  @override
  void paint(Canvas canvas, Size size) {
    final shown = rows.length > 24 * 60 ? rows.sublist(rows.length - 24 * 60) : rows;
    final grid = Paint()..color = P.line;
    for (final p in [0, 50, 100]) {
      final y = size.height * (1 - p / 100);
      canvas.drawLine(Offset(0, y), Offset(size.width, y), grid);
      final tp = TextPainter(text: TextSpan(text: '$p %', style: TextStyle(color: P.faint, fontSize: 10)),
          textDirection: TextDirection.ltr)..layout();
      tp.paint(canvas, Offset(0, (y - tp.height - 1).clamp(0, size.height - tp.height)));
    }
    if (shown.length < 2) return;
    final dx = size.width / (shown.length - 1);
    Offset at(int i) => Offset(i * dx, size.height * (1 - shown[i][3] / 100));
    for (var i = 1; i < shown.length; i++) {
      final a = shown[i - 1], b = shown[i];
      if (b[0] != a[0] + 1 || b[1] < a[1]) { // a new start
        canvas.drawLine(Offset(i * dx, 0), Offset(i * dx, size.height), Paint()..color = P.faint..strokeWidth = 1);
        continue;
      }
      final plugged = b[4] & 3 != 0;
      canvas.drawLine(at(i - 1), at(i), Paint()
        ..color = plugged ? _good : _accent
        ..strokeWidth = 2.5
        ..strokeCap = StrokeCap.round);
    }
  }

  @override
  bool shouldRepaint(_ChargePainter old) => old.rows != rows;
}

/// Bib's needs, asked every few seconds while the page is open (firmware 1.29.0 answers "pet").
class _StatsPage extends StatefulWidget {
  const _StatsPage({required this.host});
  final _HomePageState host;

  @override
  State<_StatsPage> createState() => _StatsPageState();
}

class _StatsPageState extends State<_StatsPage> {
  Timer? tick;

  @override
  void initState() {
    super.initState();
    _askBib();
    tick = Timer.periodic(const Duration(seconds: 3), (_) => _askBib());
  }

  Future<void> _askBib() => widget.host._call('send', {'line': 'pet more'});

  /// "feed" or "play": Bib does it, and its needs are asked again at once.
  Future<void> _do(String what) async {
    await widget.host._call('send', {'line': what});
    await _askBib();
  }

  @override
  void dispose() {
    tick?.cancel();
    super.dispose();
  }

  Widget _bar(String name, int pct) => Padding(
        padding: const EdgeInsets.symmetric(vertical: 8),
        child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
          Row(children: [
            Expanded(child: Text(name, style: TextStyle(fontSize: 15, color: P.text))),
            Text('$pct%', style: TextStyle(color: P.sub, fontFeatures: const [FontFeature.tabularFigures()])),
          ]),
          const SizedBox(height: 6),
          ClipRRect(
            borderRadius: BorderRadius.circular(4),
            child: LinearProgressIndicator(value: pct / 100, minHeight: 8, color: pct < 25 ? P.bad : _good),
          ),
        ]),
      );

  @override
  Widget build(BuildContext context) {
    final h = widget.host;
    return _Page(
      host: h,
      title: h.st['name'] as String? ?? tr('Bib', 'Bib', 'Биб'),
      rows: (_) {
        final pet = (h.st['pet'] as List?)?.cast<int>();
        if (pet == null) {
          final old = h._onBib != null && _HomePageState._newer('1.29.0', h._onBib!);
          return [
            Text(
                old
                    ? tr('This needs Bib’s firmware 1.29.0 or newer.', 'Selleks on vaja Bibi püsivara 1.29.0 või uuemat.', 'Для этого нужна прошивка Биба 1.29.0 или новее.')
                    : tr('Asking Bib…', 'Küsin Bibilt…', 'Спрашиваю Биба…'),
                style: TextStyle(color: P.sub))
          ];
        }
        final more = pet.length >= 10; // an older firmware does not say: the buttons are simply there
        final steps = more && pet[7] > 0 ? '${pet[5]} / ${pet[7]}' : '${pet[5]}';
        return [
          _Section(title: tr('How it is', 'Kuidas tal läheb', 'Как он'), children: [
            _bar(tr('Food', 'Toit', 'Еда'), pet[0]),
            _bar(tr('Energy', 'Energia', 'Энергия'), pet[1]),
            _bar(tr('Fun', 'Lõbu', 'Веселье'), pet[2]),
            _bar(tr('Attention', 'Hellus', 'Внимание'), pet[3]),
            _bar(tr('Walks', 'Jalutus', 'Прогулки'), pet[4]),
            const SizedBox(height: 6),
            Text(tr('Steps today: $steps', 'Samme täna: $steps', 'Шагов сегодня: $steps'), style: TextStyle(color: P.sub)),
            if (pet[6] != 0) Text(tr('Asleep right now', 'Praegu magab', 'Сейчас спит'), style: TextStyle(color: P.sub)),
            const SizedBox(height: 8),
          ]),
          Row(children: [
            Expanded(child: FilledButton(onPressed: more && pet[8] == 0 ? null : () => _do('feed'), child: Text(tr('Feed', 'Sööda', 'Кормить')))),
            const SizedBox(width: 10),
            Expanded(child: OutlinedButton(onPressed: more && pet[9] == 0 ? null : () => _do('play'), child: Text(tr('Play', 'Mängi', 'Играть')))),
          ]),
          const SizedBox(height: 10),
          Text(tr('On Bib itself you pick the food and the toy: swipe left on its face.', 'Bibil endal valid toidu ja mänguasja: tõmba näol vasakule.', 'На самом Бибе можно выбрать еду и игрушку: свайп влево по лицу.'), style: TextStyle(color: P.faint, fontSize: 13)),
        ];
      },
    );
  }
}

/// "Что нового" and its lines; nothing when there are none.
class _Notes extends StatelessWidget {
  const _Notes(this.lines);
  final List<String> lines;

  @override
  Widget build(BuildContext context) => lines.isEmpty
      ? const SizedBox.shrink()
      : Padding(
          padding: const EdgeInsets.only(top: 8),
          child: Column(crossAxisAlignment: CrossAxisAlignment.start, mainAxisSize: MainAxisSize.min, children: [
            Text(tr('What’s new:', 'Mis on uut:', 'Что нового:'), style: TextStyle(color: P.sub, fontSize: 13)),
            for (final line in lines)
              Padding(
                padding: const EdgeInsets.only(top: 4),
                child: Row(crossAxisAlignment: CrossAxisAlignment.start, children: [
                  Text('•  ', style: TextStyle(color: P.accentText)),
                  Expanded(child: Text(line, style: TextStyle(color: P.sub, fontSize: 14))),
                ]),
              ),
          ]),
        );
}

/// Bib's battery: a cell filled by the charge, green while charging, red when low.
class _Battery extends StatelessWidget {
  const _Battery({required this.percent, required this.charging});
  final int percent;
  final bool charging;

  @override
  Widget build(BuildContext context) {
    final color = charging ? P.good : (percent <= 20 ? const Color(0xFFFF453A) : P.text);
    return Row(mainAxisSize: MainAxisSize.min, children: [
      Container(
        width: 28,
        height: 14,
        padding: const EdgeInsets.all(2),
        decoration: BoxDecoration(border: Border.all(color: P.sub, width: 1.4), borderRadius: BorderRadius.circular(4)),
        child: FractionallySizedBox(
          alignment: Alignment.centerLeft,
          widthFactor: (percent / 100).clamp(0.04, 1.0),
          child: DecoratedBox(decoration: BoxDecoration(color: color, borderRadius: BorderRadius.circular(1.5))),
        ),
      ),
      Container(width: 2.5, height: 6, color: P.sub),
      const SizedBox(width: 7),
      Text('$percent%', style: TextStyle(color: P.sub, fontSize: 13, fontFeatures: [FontFeature.tabularFigures()])),
      if (charging) Ico('bolt', size: 14, color: P.good),
    ]);
  }
}

/// Bib's eyes as on the keychain: white ovals with dark pupils on a round black face, scooped from below when glad.
/// Linked, they glance about as on a turning head and blink; not linked, they sleep.
class _Eyes extends StatefulWidget {
  const _Eyes({required this.on, this.size = 88});
  final bool on;
  final double size;

  @override
  State<_Eyes> createState() => _EyesState();
}

class _EyesState extends State<_Eyes> with SingleTickerProviderStateMixin {
  late final Ticker ticker;
  final frame = ValueNotifier<int>(0);
  final rnd = Random();
  double t = 0, gx = -0.6, gy = -0.3, smile = 0.45; // where it looks (-1..1), how glad
  double toX = -0.6, toY = -0.3, toSmile = 0.45;
  double nextLook = 1.4, nextBlink = 2.2, blinkAt = -1;
  Duration last = Duration.zero;

  @override
  void initState() {
    super.initState();
    ticker = createTicker(_tick)..start();
  }

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    if (MediaQuery.disableAnimationsOf(context) == ticker.isActive) ticker.isActive ? ticker.stop() : ticker.start(); // the phone asks for no motion: still eyes
  }

  void _tick(Duration now) {
    final dt = min(0.05, (now - last).inMicroseconds / 1e6);
    last = now;
    t += dt;
    if (t > nextLook) {
      nextLook = t + 1.0 + rnd.nextDouble() * 2.4;
      final straight = rnd.nextDouble() < 0.3; // now and then right at you
      toX = straight ? 0 : rnd.nextDouble() * 2 - 1;
      toY = straight ? 0 : rnd.nextDouble() * 1.5 - 0.9;
      toSmile = rnd.nextDouble() < 0.65 ? 0.45 : 0;
    }
    if (t > nextBlink) {
      blinkAt = t;
      nextBlink = t + (rnd.nextDouble() < 0.15 ? 0.3 : 2.0 + rnd.nextDouble() * 3.5); // sometimes twice
    }
    final k = 1 - exp(-dt * 10);
    gx += (toX - gx) * k;
    gy += (toY - gy) * k;
    smile += (toSmile - smile) * (1 - exp(-dt * 5));
    frame.value++;
  }

  @override
  void dispose() {
    ticker.dispose();
    frame.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => SizedBox(width: widget.size, height: widget.size, child: CustomPaint(painter: _EyesPainter(this)));
}

class _EyesPainter extends CustomPainter {
  _EyesPainter(this.s) : super(repaint: s.frame);
  final _EyesState s;

  @override
  void paint(Canvas canvas, Size size) {
    canvas.scale(size.width / 466); // the keychain's own pixels
    final face = Path()..addOval(const Rect.fromLTWH(0, 0, 466, 466));
    canvas.drawPath(face, Paint()..color = Colors.black);
    canvas.clipPath(face);
    final on = s.widget.on;
    final since = s.t - s.blinkAt;
    final shut = s.blinkAt >= 0 && since < 0.18 ? 1 - (since / 0.09 - 1).abs() : 0.0;
    for (final side in [-1.0, 1.0]) {
      if (!on) {
        // asleep: two closed lids, rising and falling with the breath
        final y = 250 + sin(s.t * 1.7) * 8;
        canvas.drawArc(Rect.fromCenter(center: Offset(233 + side * 112, y - 22), width: 128, height: 76), 0.35, pi - 0.7, false,
            Paint()
              ..color = Colors.white60
              ..style = PaintingStyle.stroke
              ..strokeWidth = 24
              ..strokeCap = StrokeCap.round);
        continue;
      }
      // the eyes sit on a round head: turning it moves them and narrows the far one
      final angle = side * 0.55 + s.gx * 0.36;
      final persp = (cos(angle) / cos(0.55)).clamp(0.6, 1.18);
      final w = 162 * persp, h = 160 * (0.8 + 0.2 * persp);
      final eh = h * max(0.07, 1 - shut);
      canvas.save();
      canvas.translate(233 + 226.7 * sin(angle), 225 + s.gy * 56);
      canvas.rotate(side * 0.07);
      var eye = Path()..addOval(Rect.fromCenter(center: Offset.zero, width: w, height: eh));
      if (s.smile > 0.02) {
        final cut = Path()..addOval(Rect.fromCenter(center: Offset(0, eh * (0.92 - s.smile * 0.6)), width: w * 1.25, height: eh * 0.8));
        eye = Path.combine(PathOperation.difference, eye, cut);
      }
      canvas.drawPath(eye, Paint()..color = Colors.white);
      canvas.clipPath(eye);
      canvas.drawOval(Rect.fromCenter(center: Offset(s.gx * w * 0.25, s.gy * h * 0.18 - h * 0.05), width: w * 0.34, height: h * 0.42),
          Paint()..color = const Color(0xFF181818));
      canvas.restore();
    }
  }

  @override
  bool shouldRepaint(_EyesPainter old) => true;
}

// ---------- the look: two palettes, the app's own setting picks one (or the system's) ----------

const _onAccent = Color(0xFF140A05); // text on Bib's orange

/// The colours of one theme. The one in use is [P]; when it changes every widget is built again (BibApp).
class Pal {
  const Pal(this.dark,
      {required this.bg,
      required this.card,
      required this.line,
      required this.text,
      required this.sub,
      required this.faint,
      required this.chip,
      required this.field,
      required this.glow,
      required this.wx,
      required this.wxText,
      required this.wxSub,
      required this.wxCell,
      required this.accentText,
      required this.accentSoft,
      required this.good,
      required this.bad,
      required this.seg,
      required this.segOn});
  final bool dark;
  final Color bg, card, line, text, sub, faint, chip, field, glow, wxText, wxSub, wxCell, accentText, accentSoft, good, bad, seg, segOn;
  final List<Color> wx; // the weather card's gradient
}

const _darkPal = Pal(true,
    bg: Color(0xFF0B0B0C),
    card: Color(0xFF16161A),
    line: Color(0x14FFFFFF),
    text: Color(0xFFF2F0EC),
    sub: Color(0xFFB4B0A9),
    faint: Color(0xFF8C8882),
    chip: Color(0x14FFFFFF),
    field: Color(0x0FFFFFFF),
    glow: Color(0x3DFF5A1F),
    wx: [Color(0xFF1C2C47), Color(0xFF161A24), Color(0xFF141417)],
    wxText: Color(0xFFF2F0EC),
    wxSub: Color(0xFFC9D0DD),
    wxCell: Color(0x12FFFFFF),
    accentText: Color(0xFFFF8A5C),
    accentSoft: Color(0x29FF5A1F),
    good: Color(0xFF6FD9A5),
    bad: Color(0xFFFF8A7A),
    seg: Color(0xFF0E0E10),
    segOn: Color(0xFF2A2A30));

const _lightPal = Pal(false,
    bg: Color(0xFFF6F3EE),
    card: Color(0xFFFFFFFF),
    line: Color(0xFFECE6DD),
    text: Color(0xFF161514),
    sub: Color(0xFF5E5A54),
    faint: Color(0xFF6F6A62),
    chip: Color(0xFFEFEAE2),
    field: Color(0xFFF4F0EA),
    glow: Color(0x2EFF5A1F),
    wx: [Color(0xFFDCE8FA), Color(0xFFEEF2F8), Color(0xFFFFFFFF)],
    wxText: Color(0xFF161514),
    wxSub: Color(0xFF3C4860),
    wxCell: Color(0xBFFFFFFF),
    accentText: Color(0xFFA8380B),
    accentSoft: Color(0xFFFFE6DB),
    good: Color(0xFF1E8A57),
    bad: Color(0xFFC2352B),
    seg: Color(0xFFEFEAE2),
    segOn: Color(0xFFFFFFFF));

// ignore: non_constant_identifier_names
Pal P = _darkPal;
final appTheme = ValueNotifier<String>('system'); // system | light | dark, kept by the native side ("setTheme")

ThemeData _theme(Pal p) {
  final scheme = p.dark
      ? ColorScheme.dark(primary: _accent, secondary: _accent, surface: p.card, onPrimary: _onAccent, onSurface: p.text, outline: p.faint)
      : ColorScheme.light(primary: _accent, secondary: _accent, surface: p.card, onPrimary: _onAccent, onSurface: p.text, outline: p.faint);
  return ThemeData(
    brightness: p.dark ? Brightness.dark : Brightness.light,
    scaffoldBackgroundColor: p.bg,
    colorScheme: scheme,
    dividerColor: p.line,
    progressIndicatorTheme: ProgressIndicatorThemeData(linearTrackColor: p.chip, linearMinHeight: 6),
    cardTheme: CardThemeData(
      color: p.card,
      elevation: 0,
      margin: const EdgeInsets.only(bottom: 14),
      shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(22), side: BorderSide(color: p.line)),
    ),
    appBarTheme: AppBarTheme(
      backgroundColor: p.bg,
      foregroundColor: p.text,
      elevation: 0,
      scrolledUnderElevation: 0,
      titleTextStyle: TextStyle(fontSize: 22, fontWeight: FontWeight.w700, color: p.text),
    ),
    dialogTheme: DialogThemeData(backgroundColor: p.card),
    bottomSheetTheme: BottomSheetThemeData(backgroundColor: p.card),
    textButtonTheme: TextButtonThemeData(style: TextButton.styleFrom(foregroundColor: p.accentText)),
  );
}

// ---------- Bib's own line icons, drawn instead of the stock ones ----------

class Ico extends StatelessWidget {
  const Ico(this.name, {super.key, this.size = 22, this.color});
  final String name;
  final double size;
  final Color? color;

  @override
  Widget build(BuildContext context) =>
      SizedBox.square(dimension: size, child: CustomPaint(painter: _IcoPainter(name, color ?? P.text)));
}

class _IcoPainter extends CustomPainter {
  _IcoPainter(this.name, this.color);
  final String name;
  final Color color;

  @override
  void paint(Canvas c, Size size) {
    c.scale(size.width / 24);
    final s = Paint()
      ..color = color
      ..style = PaintingStyle.stroke
      ..strokeWidth = 1.8
      ..strokeCap = StrokeCap.round
      ..strokeJoin = StrokeJoin.round;
    final f = Paint()..color = color;
    void line(double a, double b, double x, double y) => c.drawLine(Offset(a, b), Offset(x, y), s);
    void poly(List<double> p) {
      final path = Path()..moveTo(p[0], p[1]);
      for (var i = 2; i < p.length; i += 2) {
        path.lineTo(p[i], p[i + 1]);
      }
      c.drawPath(path, s);
    }

    void ring(double x, double y, double r) => c.drawCircle(Offset(x, y), r, s);
    void arc(double r, double from, double sweep) =>
        c.drawArc(Rect.fromCircle(center: const Offset(12, 12), radius: r), from, sweep, false, s);
    switch (name) {
      case 'book':
        c.drawPath(
            Path()
              ..moveTo(4, 5.5)
              ..cubicTo(6.5, 4.5, 9, 4.5, 12, 6.5)
              ..cubicTo(15, 4.5, 17.5, 4.5, 20, 5.5)
              ..lineTo(20, 18.5)
              ..cubicTo(17.5, 17.5, 15, 17.5, 12, 19.5)
              ..cubicTo(9, 17.5, 6.5, 17.5, 4, 18.5)
              ..close(),
            s);
        line(12, 6.5, 12, 19.5);
      case 'sliders':
        line(4, 8, 13, 8);
        line(17, 8, 20, 8);
        ring(15, 8, 2);
        line(4, 16, 7, 16);
        line(11, 16, 20, 16);
        ring(9, 16, 2);
      case 'back':
        poly([15, 5, 8, 12, 15, 19]);
      case 'next':
        poly([9, 5, 16, 12, 9, 19]);
      case 'qr':
        for (final o in const [Offset(4, 4), Offset(14, 4), Offset(4, 14)]) {
          c.drawRRect(RRect.fromRectAndRadius(o & const Size(6, 6), const Radius.circular(1.2)), s);
        }
        for (final o in const [Offset(14, 14), Offset(18.4, 14), Offset(16.2, 16.2), Offset(18.4, 18.4)]) {
          c.drawRect(o & const Size(2, 2), f);
        }
      case 'calendar': // a page with two rings and a few days
        c.drawRRect(RRect.fromRectAndRadius(const Rect.fromLTWH(3.5, 5, 17, 15.5), const Radius.circular(2.6)), s);
        line(3.5, 9.5, 20.5, 9.5);
        line(8, 3, 8, 6.5);
        line(16, 3, 16, 6.5);
        for (final o in const [Offset(7, 12.5), Offset(11, 12.5), Offset(15, 12.5), Offset(7, 16), Offset(11, 16)]) {
          c.drawRect(o & const Size(2, 2), f);
        }
      case 'phone': // a handset
        c.drawPath(Path()..moveTo(8.3, 4)..lineTo(5.3, 4)..cubicTo(4.5, 4, 3.9, 4.6, 4, 5.4)..cubicTo(4.6, 13.4, 10.6, 19.4, 18.6, 20)..cubicTo(19.4, 20.1, 20, 19.5, 20, 18.7)..lineTo(20, 15.7)..lineTo(15.8, 14.2)..lineTo(13.9, 16.1)..cubicTo(11.2, 14.8, 9.2, 12.8, 7.9, 10.1)..lineTo(9.8, 8.2)..close(), s);
      case 'gallery':
        c.drawRRect(RRect.fromRectAndRadius(const Rect.fromLTWH(3.5, 4.5, 17, 15), const Radius.circular(2.6)), s);
        c.drawCircle(const Offset(9, 9.5), 1.7, f);
        poly([4.5, 17.5, 9.5, 12.5, 13, 16, 15.5, 13.5, 19.5, 17.5]);
      case 'drag':
        line(5, 8, 19, 8);
        line(5, 12, 19, 12);
        line(5, 16, 19, 16);
      case 'down':
        poly([5, 9, 12, 16, 19, 9]);
      case 'up':
        poly([5, 15, 12, 8, 19, 15]);
      case 'sound':
        c.drawCircle(const Offset(12, 12), 2.6, f);
        arc(6.4, pi * 0.75, pi * 0.5);
        arc(6.4, -pi * 0.25, pi * 0.5);
        arc(10.5, pi * 0.75, pi * 0.5);
        arc(10.5, -pi * 0.25, pi * 0.5);
      case 'volume':
        c.drawPath(
            Path()
              ..moveTo(3.5, 9.5)
              ..lineTo(7.5, 9.5)
              ..lineTo(12, 5.5)
              ..lineTo(12, 18.5)
              ..lineTo(7.5, 14.5)
              ..lineTo(3.5, 14.5)
              ..close(),
            f);
        arc(4, -pi * 0.25, pi * 0.5);
        arc(7.5, -pi * 0.28, pi * 0.56);
      case 'stop':
        c.drawRRect(RRect.fromLTRBR(7, 7, 17, 17, const Radius.circular(2.5)), f);
      case 'play':
        c.drawPath(Path()..moveTo(8, 5.5)..lineTo(18.5, 12)..lineTo(8, 18.5)..close(), f);
      case 'search':
        ring(11, 11, 6.5);
        line(16, 16, 20, 20);
      case 'mic':
        c.drawRRect(RRect.fromLTRBR(9, 3, 15, 14, const Radius.circular(3)), s);
        c.drawArc(Rect.fromCircle(center: const Offset(12, 11), radius: 6.5), 0, pi, false, s);
        line(12, 17.5, 12, 21);
      case 'camera':
        c.drawPath(
            Path()
              ..moveTo(5.5, 6.5)
              ..lineTo(7.7, 6.5)
              ..lineTo(9.2, 4.5)
              ..lineTo(14.8, 4.5)
              ..lineTo(16.3, 6.5)
              ..lineTo(18.5, 6.5)
              ..quadraticBezierTo(20.5, 6.5, 20.5, 8.5)
              ..lineTo(20.5, 17.5)
              ..quadraticBezierTo(20.5, 19.5, 18.5, 19.5)
              ..lineTo(5.5, 19.5)
              ..quadraticBezierTo(3.5, 19.5, 3.5, 17.5)
              ..lineTo(3.5, 8.5)
              ..quadraticBezierTo(3.5, 6.5, 5.5, 6.5)
              ..close(),
            s);
        ring(12, 13, 3.4);
      case 'note':
        c.drawRRect(RRect.fromLTRBR(4, 5, 20, 16, const Radius.circular(3)), s);
        line(7, 19, 17, 19);
        line(8, 9.5, 16, 9.5);
        line(8, 12.5, 13, 12.5);
      case 'friend': // two Bibs side by side, their eyes cut out of the discs
        final cut = Paint()..blendMode = BlendMode.clear;
        void eyes(double x, double y, double gap, double w, double h) {
          for (final dx in [-gap, gap]) {
            c.drawOval(Rect.fromCenter(center: Offset(x + dx, y), width: w, height: h), cut);
          }
        }
        c.saveLayer(const Rect.fromLTWH(-2, -2, 28, 28), Paint());
        c.drawCircle(const Offset(8, 14.6), 7.6, f);
        eyes(8, 14.2, 2.5, 2.8, 4);
        c.drawCircle(const Offset(17.2, 8.6), 8.2, cut);
        c.drawCircle(const Offset(17.2, 8.6), 6.6, f);
        eyes(17.2, 8.3, 2.2, 2.5, 3.5);
        c.restore();
      case 'battery':
        c.drawRRect(RRect.fromLTRBR(2.5, 7, 19.5, 17, const Radius.circular(3)), s);
        line(22, 10.5, 22, 13.5);
        c.drawRRect(RRect.fromLTRBR(5, 9.5, 13, 14.5, const Radius.circular(1.5)), f);
      case 'update':
        line(12, 4, 12, 15);
        poly([7.5, 10.5, 12, 15, 16.5, 10.5]);
        line(5, 19.5, 19, 19.5);
      case 'plus':
        line(12, 5, 12, 19);
        line(5, 12, 19, 12);
      case 'close':
        line(6, 6, 18, 18);
        line(18, 6, 6, 18);
      case 'check':
        poly([5.5, 12.5, 10, 17, 18.5, 7.5]);
      case 'info':
        ring(12, 12, 9.2);
        line(12, 11, 12, 16.5);
        c.drawCircle(const Offset(12, 7.6), 1.2, f);
      case 'edit':
        poly([4, 20, 4.8, 16, 15.5, 5.3, 18.7, 8.5, 8, 19.2, 4, 20]);
        line(13.5, 7.3, 16.7, 10.5);
      case 'trash':
        line(4, 7, 20, 7);
        poly([9, 7, 9.8, 4.5, 14.2, 4.5, 15, 7]);
        poly([6.5, 7, 7.5, 19.5, 16.5, 19.5, 17.5, 7]);
      case 'refresh':
        arc(7.5, 0, pi * 1.75);
        poly([17.3, 6.7, 19.5, 8.8]);
        poly([19.5, 4.4, 19.5, 8.8, 15.1, 8.8]);
      case 'bolt':
        c.drawPath(
            Path()
              ..moveTo(13, 2.5)
              ..lineTo(5.5, 13.5)
              ..lineTo(11.5, 13.5)
              ..lineTo(10.5, 21.5)
              ..lineTo(18.5, 10.5)
              ..lineTo(12.5, 10.5)
              ..close(),
            f);
      case 'apps':
        c.drawRRect(RRect.fromLTRBR(3.5, 3.5, 10.5, 10.5, const Radius.circular(2.5)), s);
        c.drawRRect(RRect.fromLTRBR(13.5, 3.5, 20.5, 10.5, const Radius.circular(2.5)), s);
        c.drawRRect(RRect.fromLTRBR(3.5, 13.5, 10.5, 20.5, const Radius.circular(2.5)), s);
        ring(17, 17, 3.5);
      case 'mood': // Bib's own happy eyes: round, the cheeks pushing their bottoms up
        for (final x in [6.5, 17.5]) {
          c.drawPath(
              Path.combine(PathOperation.difference, Path()..addOval(Rect.fromCenter(center: Offset(x, 11.5), width: 10.4, height: 16)),
                  Path()..addOval(Rect.fromCenter(center: Offset(x, 22.5), width: 20, height: 12))),
              f);
        }
      case 'keys': // the round keychain and its two keys, as on the real one (_KeysPainter)
        ring(11.5, 12, 8);
        for (final (deg, half) in [(45.0, 2.6), (128.0, 1.4)]) {
          c.save();
          c.translate(11.5, 12);
          c.rotate(deg * pi / 180);
          c.drawLine(Offset(-half, -10.6), Offset(half, -10.6), s..strokeWidth = 2.4);
          c.restore();
        }
        s.strokeWidth = 1.8;
      case 'sun':
        ring(12, 12, 4);
        for (var i = 0; i < 8; i++) {
          final a = i * pi / 4;
          line(12 + 7 * cos(a), 12 + 7 * sin(a), 12 + 9.3 * cos(a), 12 + 9.3 * sin(a));
        }
      case 'moon':
        c.drawPath(
            Path.combine(PathOperation.difference, Path()..addOval(Rect.fromCircle(center: const Offset(12, 12.5), radius: 8)),
                Path()..addOval(Rect.fromCircle(center: const Offset(17, 7.5), radius: 6.5))),
            s);
      case 'auto': // half light, half dark
        ring(12, 12, 8.5);
        c.drawArc(Rect.fromCircle(center: const Offset(12, 12), radius: 8.5), pi / 2, pi, true, f);
      case 'leaf':
        c.drawPath(
            Path()
              ..moveTo(5.5, 18.5)
              ..quadraticBezierTo(4, 6, 19.5, 4.5)
              ..quadraticBezierTo(18, 20, 5.5, 18.5)
              ..close(),
            s);
        line(5.5, 18.5, 13, 11);
      case 'clock':
        ring(12, 12, 8.5);
        poly([12, 7.5, 12, 12, 15, 14]);
      case 'shake': // the keychain with motion on both sides
        c.drawRRect(RRect.fromLTRBR(8.5, 5, 15.5, 19, const Radius.circular(2.5)), s);
        for (final (x, k) in [(5, -1.0), (19, 1.0)]) {
          c.drawPath(Path()..moveTo(x.toDouble(), 8.5)..quadraticBezierTo(x + 1.8 * k, 12, x.toDouble(), 15.5), s);
        }
      case 'steps': // two footprints, one ahead
        for (final (x, y) in [(8.0, 10.5), (16.0, 6.5)]) {
          c.drawOval(Rect.fromCenter(center: Offset(x, y), width: 5, height: 7.5), s);
          c.drawOval(Rect.fromCenter(center: Offset(x, y + 7.5), width: 3.4, height: 3.4), s);
        }
      case 'wind':
        line(3, 9, 14, 9);
        c.drawArc(Rect.fromCircle(center: const Offset(14, 6.5), radius: 2.5), pi / 2, -pi * 1.5, false, s);
        line(3, 13.5, 17, 13.5);
        c.drawArc(Rect.fromCircle(center: const Offset(17, 16), radius: 2.5), -pi / 2, pi * 1.5, false, s);
        line(3, 18, 9, 18);
      case 'lock':
        c.drawRRect(RRect.fromLTRBR(5.5, 11, 18.5, 19.5, const Radius.circular(2.5)), s);
        c.drawPath(Path()..moveTo(8.5, 11)..lineTo(8.5, 8.5)..arcToPoint(const Offset(15.5, 8.5), radius: const Radius.circular(3.5))..lineTo(15.5, 11), s);
      case 'facedown': // lying flat, asleep
        line(3.5, 19.5, 20.5, 19.5);
        c.drawRRect(RRect.fromLTRBR(6, 14.5, 18, 17.5, const Radius.circular(1.5)), s);
        poly([12, 4.5, 17, 4.5, 12, 10.5, 17, 10.5]);
      case 'bang': // a burst
        c.drawPath(
            Path()
              ..addPolygon([
                for (var i = 0; i < 16; i++)
                  Offset(12 + (i.isEven ? 9 : 4.6) * cos(i * pi / 8 - pi / 2), 12 + (i.isEven ? 9 : 4.6) * sin(i * pi / 8 - pi / 2)),
              ], true),
            s);
      case 'tag':
        c.drawPath(
            Path()
              ..moveTo(4, 6)
              ..quadraticBezierTo(4, 4, 6, 4)
              ..lineTo(12, 4)
              ..lineTo(20.5, 12.5)
              ..lineTo(12.5, 20.5)
              ..lineTo(4, 12)
              ..close(),
            s);
        c.drawCircle(const Offset(8.5, 8.5), 1.5, f);
    }
  }

  @override
  bool shouldRepaint(_IcoPainter old) => old.name != name || old.color != color;
}

/// The weather as a drawing, from a WMO code (+100: the night).
class _WxIcon extends StatelessWidget {
  const _WxIcon(this.code, {this.size = 60, required this.color});
  final int code;
  final double size;
  final Color color;

  @override
  Widget build(BuildContext context) => SizedBox.square(dimension: size, child: CustomPaint(painter: _WxPainter(code, color)));
}

class _WxPainter extends CustomPainter {
  _WxPainter(this.code, this.color);
  final int code;
  final Color color;

  @override
  void paint(Canvas c, Size size) {
    c.scale(size.width / 64);
    final s = Paint()
      ..color = color
      ..style = PaintingStyle.stroke
      ..strokeWidth = 2.6
      ..strokeCap = StrokeCap.round
      ..strokeJoin = StrokeJoin.round;
    final night = code >= 100, w = code % 100;
    void sun(Offset o, double r) {
      if (night) {
        c.drawPath(
            Path.combine(PathOperation.difference, Path()..addOval(Rect.fromCircle(center: o, radius: r + 2)),
                Path()..addOval(Rect.fromCircle(center: o + Offset(r * 0.6, -r * 0.5), radius: r * 0.9))),
            s);
        return;
      }
      c.drawCircle(o, r, s);
      for (var i = 0; i < 8; i++) {
        final a = i * pi / 4, d = Offset(cos(a), sin(a));
        c.drawLine(o + d * (r + 5), o + d * (r + 10), s);
      }
    }

    void cloud(double dy) {
      c.drawPath(
          Path()
            ..moveTo(18, 44 + dy)
            ..cubicTo(10, 44 + dy, 10, 32 + dy, 19, 32 + dy)
            ..cubicTo(20, 22 + dy, 36, 20 + dy, 39, 30 + dy)
            ..cubicTo(48, 27 + dy, 54, 34 + dy, 51, 41 + dy)
            ..cubicTo(50, 43 + dy, 48, 44 + dy, 46, 44 + dy)
            ..close(),
          s);
    }

    if (w <= 1) {
      sun(const Offset(32, 32), 11);
    } else if (w <= 3) {
      if (w == 2) sun(const Offset(24, 22), 7);
      cloud(4);
    } else if (w == 45 || w == 48) {
      for (final y in [24.0, 32.0, 40.0]) {
        c.drawLine(Offset(12, y), Offset(52, y), s);
      }
    } else if ((w >= 71 && w <= 77) || w == 85 || w == 86) {
      for (var i = 0; i < 3; i++) {
        final a = i * pi / 3, d = Offset(cos(a), sin(a)) * 20;
        c.drawLine(const Offset(32, 32) - d, const Offset(32, 32) + d, s);
      }
    } else if (w >= 95) {
      cloud(-6);
      c.drawPath(
          Path()
            ..moveTo(34, 42)
            ..lineTo(28, 51)
            ..lineTo(34, 51)
            ..lineTo(30, 60),
          s);
    } else {
      cloud(-6);
      for (final x in [24.0, 32.0, 40.0]) {
        c.drawLine(Offset(x, 46), Offset(x - 3, 54), s);
      }
    }
  }

  @override
  bool shouldRepaint(_WxPainter old) => old.code != code || old.color != color;
}

/// The WMO weather codes, in words.
String _wxWord(int code) {
  final w = code % 100;
  if (w == 0) return code >= 100 ? tr('Clear night', 'Selge öö', 'Ясная ночь') : tr('Clear', 'Selge', 'Ясно');
  if (w == 1) return tr('Mostly clear', 'Peamiselt selge', 'Почти ясно');
  if (w == 2) return tr('Partly cloudy', 'Vahelduv pilvisus', 'Переменная облачность');
  if (w == 3) return tr('Overcast', 'Pilves', 'Пасмурно');
  if (w == 45 || w == 48) return tr('Fog', 'Udu', 'Туман');
  if (w >= 51 && w <= 57) return tr('Drizzle', 'Uduvihm', 'Морось');
  if (w >= 61 && w <= 67) return tr('Rain', 'Vihm', 'Дождь');
  if (w >= 71 && w <= 77) return tr('Snow', 'Lumi', 'Снег');
  if (w >= 80 && w <= 82) return tr('Showers', 'Hoovihm', 'Ливень');
  if (w == 85 || w == 86) return tr('Snowfall', 'Lumesadu', 'Снегопад');
  if (w >= 95) return tr('Thunderstorm', 'Äike', 'Гроза');
  return '';
}

String _deg(int v) => v < 0 ? '−${-v}' : '$v';

// ---------- small pieces the pages share ----------

/// The main action: Bib's orange, a little gradient, full width.
class _Pill extends StatelessWidget {
  const _Pill({required this.label, this.icon, this.onTap});
  final String label;
  final String? icon;
  final VoidCallback? onTap;

  @override
  // The glow sits outside the Material: drawn as its ink it was clipped to the button's box, a square shadow.
  Widget build(BuildContext context) => Opacity(
        opacity: onTap == null ? 0.45 : 1,
        child: Semantics(button: true, enabled: onTap != null, child: DecoratedBox(
          decoration: BoxDecoration(
            borderRadius: BorderRadius.circular(26),
            boxShadow: const [BoxShadow(color: Color(0x40FF5A1F), blurRadius: 24, offset: Offset(0, 8))],
          ),
          child: Material(
          color: Colors.transparent,
          child: Ink(
            height: 52,
            decoration: BoxDecoration(
              borderRadius: BorderRadius.circular(26),
              gradient: const LinearGradient(begin: Alignment.topCenter, end: Alignment.bottomCenter, colors: [Color(0xFFFF6A33), Color(0xFFF2521A)]),
            ),
            child: InkWell(
              borderRadius: BorderRadius.circular(26),
              onTap: onTap,
              child: Padding(padding: const EdgeInsets.symmetric(horizontal: 14), child: Row(mainAxisAlignment: MainAxisAlignment.center, children: [
                if (icon != null) ...[Ico(icon!, color: _onAccent), const SizedBox(width: 10)],
                // a long name or a wordy language: smaller, not cut
                Flexible(child: FittedBox(fit: BoxFit.scaleDown, child: Text(label, style: const TextStyle(fontSize: 16, fontWeight: FontWeight.w600, color: _onAccent)))),
              ])),
            ),
          ),
        ),
        )),
      );
}

/// The second action next to the main one: an outline, the same height.
class _GhostPill extends StatelessWidget {
  const _GhostPill({required this.label, this.onTap});
  final String label;
  final VoidCallback? onTap;

  @override
  Widget build(BuildContext context) => Opacity(
        opacity: onTap == null ? 0.45 : 1,
        child: Semantics(button: true, enabled: onTap != null, child: Material(
          color: Colors.transparent,
          shape: StadiumBorder(side: BorderSide(color: P.dark ? const Color(0x33FFFFFF) : const Color(0xFFD9D1C5), width: 1.4)),
          child: InkWell(
            customBorder: const StadiumBorder(),
            onTap: onTap,
            child: SizedBox(height: 52, child: Center(child: Text(label, style: TextStyle(fontSize: 15, fontWeight: FontWeight.w600, color: P.text)))),
          ),
        )),
      );
}

/// Room for a finger round a small button: it looks as it did, but answers to 48 px of height and width.
class _Roomy extends StatelessWidget {
  const _Roomy({required this.child, required this.onTap, this.label, this.selected});
  final Widget child; // with its own ripple and the same action
  final VoidCallback? onTap;
  final String? label;
  final bool? selected;

  @override
  Widget build(BuildContext context) => MergeSemantics(
        child: Semantics(
          button: true,
          enabled: onTap != null,
          label: label,
          selected: selected,
          child: GestureDetector(
            behavior: HitTestBehavior.opaque,
            excludeFromSemantics: true,
            onTap: onTap,
            child: ConstrainedBox(
              constraints: const BoxConstraints(minWidth: 48, minHeight: 48),
              child: Center(widthFactor: 1, heightFactor: 1, child: child),
            ),
          ),
        ),
      );
}

/// A small action inside a row.
class _SmallPill extends StatelessWidget {
  const _SmallPill(this.label, this.onTap);
  final String label;
  final VoidCallback? onTap;

  @override
  Widget build(BuildContext context) => _Roomy(onTap: onTap, child: Material(
        color: P.accentSoft,
        shape: const StadiumBorder(),
        child: InkWell(
          customBorder: const StadiumBorder(),
          onTap: onTap,
          child: Container(
            height: 36,
            padding: const EdgeInsets.symmetric(horizontal: 14),
            alignment: Alignment.center,
            child: Text(label, style: TextStyle(fontSize: 14, fontWeight: FontWeight.w600, color: P.accentText)),
          ),
        ),
      ));
}

/// A round icon button at the top of the home screen; a dot when something waits there.
class _RoundIcon extends StatelessWidget {
  const _RoundIcon(this.icon, {required this.label, required this.onTap, this.dot = false});
  final String icon, label;
  final VoidCallback onTap;
  final bool dot;

  @override
  Widget build(BuildContext context) => Stack(children: [
        Material(
          color: P.dark ? P.chip : P.card,
          shape: CircleBorder(side: BorderSide(color: P.line)),
          child: InkWell(
            customBorder: const CircleBorder(),
            onTap: onTap,
            child: Tooltip(message: label, child: SizedBox.square(dimension: 44, child: Center(child: Ico(icon)))),
          ),
        ),
        if (dot) const Positioned(right: 2, top: 2, child: CircleAvatar(radius: 5, backgroundColor: _accent)),
      ]);
}

class _Back extends StatelessWidget {
  const _Back();

  @override
  Widget build(BuildContext context) =>
      IconButton(tooltip: tr('Back', 'Tagasi', 'Назад'), onPressed: () => Navigator.maybePop(context), icon: const Ico('back', size: 24));
}

/// A rounded chip with a few words, maybe tappable.
class _Chip extends StatelessWidget {
  const _Chip({required this.children, this.onTap, this.label});
  final List<Widget> children;
  final VoidCallback? onTap;
  final String? label; // said before its words by a screen reader

  @override
  Widget build(BuildContext context) => _Roomy(onTap: onTap, label: label, child: Material(
        color: P.chip,
        shape: const StadiumBorder(),
        child: InkWell(
          customBorder: const StadiumBorder(),
          onTap: onTap,
          child: Padding(
            padding: const EdgeInsets.symmetric(horizontal: 11, vertical: 6),
            child: Row(mainAxisSize: MainAxisSize.min, children: children),
          ),
        ),
      ));
}

/// Bib's face, small: a black disc and two eyes.
class _MiniFace extends StatelessWidget {
  const _MiniFace(this.size);
  final double size;

  @override
  Widget build(BuildContext context) => Container(
        width: size,
        height: size,
        decoration: BoxDecoration(color: Colors.black, shape: BoxShape.circle, border: Border.all(color: P.line)),
        child: Row(mainAxisAlignment: MainAxisAlignment.center, children: [
          for (final i in [0, 1]) ...[
            if (i == 1) SizedBox(width: size * 0.13),
            Container(
                width: size * 0.23,
                height: size * 0.27,
                decoration: BoxDecoration(color: Colors.white, borderRadius: BorderRadius.all(Radius.elliptical(size * 0.115, size * 0.135)))),
          ],
        ]),
      );
}

/// A tick box: Bib's orange when done.
class _Tick extends StatelessWidget {
  const _Tick(this.done);
  final bool done;

  @override
  Widget build(BuildContext context) => Container(
        width: 22,
        height: 22,
        decoration: BoxDecoration(
          color: done ? _accent : null,
          borderRadius: BorderRadius.circular(7),
          border: done ? null : Border.all(color: P.faint, width: 2),
        ),
        child: done ? const Center(child: Ico('check', size: 16, color: _onAccent)) : null,
      );
}

/// Done (a green tick) or not yet (an empty ring).
class _Dot extends StatelessWidget {
  const _Dot(this.done);
  final bool done;

  @override
  Widget build(BuildContext context) => Container(
        width: 22,
        height: 22,
        decoration: BoxDecoration(
            shape: BoxShape.circle, color: done ? P.good : null, border: done ? null : Border.all(color: P.faint, width: 1.6)),
        child: done ? Center(child: Ico('check', size: 15, color: P.dark ? const Color(0xFF0B2A1B) : Colors.white)) : null,
      );
}

/// A group of rows under a small heading, as one card.
class _Group extends StatelessWidget {
  const _Group(this.title, this.children);
  final String title;
  final List<Widget> children;

  @override
  Widget build(BuildContext context) => Padding(
        padding: const EdgeInsets.only(bottom: 22),
        child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
          Padding(
            padding: const EdgeInsets.only(left: 4, bottom: 8),
            child: Text(title, style: TextStyle(fontSize: 13, fontWeight: FontWeight.w600, color: P.sub)),
          ),
          Container(
            clipBehavior: Clip.antiAlias,
            decoration: BoxDecoration(color: P.card, borderRadius: BorderRadius.circular(22), border: Border.all(color: P.line)),
            child: Material(type: MaterialType.transparency, child: Column(children: [ // a row's ripple shows on the card
              for (final (i, c) in children.indexed) ...[if (i > 0) Divider(height: 1, thickness: 1, color: P.line), c],
            ])),
          ),
        ]),
      );
}

/// One row of a group: a tinted icon, what it is, how it stands; a chevron when it opens something.
class _Row extends StatelessWidget {
  const _Row({required this.title, this.icon, this.tint = _accent, this.sub, this.good = false, this.bad = false, this.onTap, this.trailing});
  final String title;
  final String? icon, sub;
  final Color tint;
  final bool good, bad;
  final VoidCallback? onTap;
  final Widget? trailing;

  @override
  Widget build(BuildContext context) => MergeSemantics(child: InkWell(
        onTap: onTap,
        child: ConstrainedBox(
          constraints: const BoxConstraints(minHeight: 64),
          child: Padding(
            padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 10),
            child: Row(children: [
              if (icon != null) ...[
                Container(
                  width: 36,
                  height: 36,
                  decoration: BoxDecoration(color: tint.withAlpha(P.dark ? 40 : 30), borderRadius: BorderRadius.circular(11)),
                  child: Center(child: Ico(icon!, size: 20, color: tint)),
                ),
                const SizedBox(width: 14),
              ],
              Expanded(
                child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                  Text(title, style: TextStyle(fontSize: 16, color: P.text)),
                  if (sub != null)
                    Padding(
                      padding: const EdgeInsets.only(top: 2),
                      child: Text(sub!, style: TextStyle(fontSize: 13, color: good ? P.good : (bad ? P.accentText : P.sub))),
                    ),
                ]),
              ),
              if (trailing != null) trailing! else if (onTap != null) Ico('next', size: 18, color: P.faint),
            ]),
          ),
        ),
      ));
}

/// One of a few, side by side.
class _Seg extends StatelessWidget {
  const _Seg({required this.options, required this.value, required this.onPick, this.icons});
  final List<(String, String)> options; // (value, label)
  final String value;
  final void Function(String) onPick;
  final List<String>? icons; // one per option, before its label

  @override
  Widget build(BuildContext context) => Container(
        padding: const EdgeInsets.all(4),
        decoration: BoxDecoration(color: P.seg, borderRadius: BorderRadius.circular(14)),
        child: Row(children: [
          for (final (i, (v, label)) in options.indexed)
            Expanded(
              child: Semantics(button: true, selected: v == value, child: Material(
                color: v == value ? P.segOn : Colors.transparent,
                elevation: v == value && !P.dark ? 1 : 0,
                borderRadius: BorderRadius.circular(10),
                child: InkWell(
                  borderRadius: BorderRadius.circular(10),
                  onTap: () => onPick(v),
                  child: SizedBox(
                    height: 44,
                    child: Row(mainAxisAlignment: MainAxisAlignment.center, children: [
                      if (icons != null) ...[Ico(icons![i], size: 17, color: v == value ? P.text : P.sub), const SizedBox(width: 6)],
                      Flexible(
                        child: Text(label,
                            maxLines: 1,
                            overflow: TextOverflow.fade,
                            softWrap: false,
                            style: TextStyle(
                                fontSize: 14, fontWeight: v == value ? FontWeight.w600 : FontWeight.w400, color: v == value ? P.text : P.sub)),
                      ),
                    ]),
                  ),
                ),
              )),
            ),
        ]),
      );
}

/// A big drawing at the top of a page: the thing's icon in a soft disc of its colour.
class _Big extends StatelessWidget {
  const _Big(this.icon, [this.tint = _accent]);
  final String icon;
  final Color tint;

  @override
  Widget build(BuildContext context) => Padding(
        padding: const EdgeInsets.only(bottom: 14, top: 4),
        child: Center(
          child: Container(
            width: 88,
            height: 88,
            decoration: BoxDecoration(
              shape: BoxShape.circle,
              gradient: RadialGradient(colors: [tint.withAlpha(P.dark ? 70 : 50), tint.withAlpha(P.dark ? 18 : 12)]),
            ),
            child: Center(child: Ico(icon, size: 46, color: tint)),
          ),
        ),
      );
}

/// One line of how it stands: a tick, or what is missing.
class _Status extends StatelessWidget {
  const _Status({required this.done, required this.good, required this.bad});
  final bool done;
  final String good, bad;

  @override
  Widget build(BuildContext context) => Row(children: [
        done ? const _Dot(true) : Ico('info', color: P.accentText),
        const SizedBox(width: 10),
        Expanded(child: Text(done ? good : bad, style: TextStyle(fontSize: 16, color: done ? P.good : P.accentText))),
      ]);
}

// ---------- the app's own settings ----------

/// The first start: which language, before anything else is shown.
class _FirstLanguage extends StatelessWidget {
  const _FirstLanguage({required this.onPick});
  final void Function(String) onPick;

  @override
  Widget build(BuildContext context) => Scaffold(
        body: SafeArea(
          child: Center(
            child: ListView(shrinkWrap: true, padding: const EdgeInsets.all(28), children: [
              const Center(child: _MiniFace(96)),
              const SizedBox(height: 22),
              Text('Language · Keel · Язык', textAlign: TextAlign.center, style: TextStyle(fontSize: 18, fontWeight: FontWeight.w600, color: P.text)),
              const SizedBox(height: 22),
              for (final l in languages.entries)
                Card(
                  clipBehavior: Clip.antiAlias,
                  child: InkWell(
                    onTap: () => onPick(l.key),
                    child: Padding(
                      padding: const EdgeInsets.symmetric(vertical: 18),
                      child: Text(l.value, textAlign: TextAlign.center, style: TextStyle(fontSize: 17, color: P.text)),
                    ),
                  ),
                ),
            ]),
          ),
        ),
      );
}

class _AppSettingsPage extends StatelessWidget {
  const _AppSettingsPage({required this.host});
  final _HomePageState host;

  @override
  Widget build(BuildContext context) => Scaffold(
        appBar: AppBar(leading: const _Back(), title: Text(tr('Settings', 'Seaded', 'Настройки'))),
        body: ListenableBuilder(listenable: Listenable.merge([host.changes, appTheme]), builder: (ctx, _) => _body()),
      );

  Widget _body() {
    final h = host, st = h.st;
    final name = st['name'] as String?;
    final input = st['input'] as num?;
    final ask = st['askReady'] == true;
    final peer = st['farState'] == 'peer';
    final friend = (st['friendName'] as String?)?.isNotEmpty == true ? st['friendName'] as String : tr('Friend', 'Sõber', 'Друг');
    final muted = (st['muted'] as num?)?.toInt() ?? 0;
    final newApp = h.rel['appNew'] as String?;
    final onBib = h._onBib, newBib = h.rel['firmwareNew'] as String?;
    final pct = h._pct;
    return ListView(padding: const EdgeInsets.fromLTRB(18, 4, 18, 32), children: [
      Container(
        margin: const EdgeInsets.only(bottom: 22),
        decoration: BoxDecoration(
          borderRadius: BorderRadius.circular(22),
          border: Border.all(color: P.line),
          gradient: LinearGradient(
            begin: Alignment.topLeft,
            end: Alignment.bottomRight,
            colors: [Color.alphaBlend(_accent.withAlpha(P.dark ? 46 : 34), P.card), Color.alphaBlend(_accent.withAlpha(P.dark ? 10 : 8), P.card), P.card],
            stops: const [0, 0.55, 1],
          ),
        ),
        child: Material(
          type: MaterialType.transparency,
          child: InkWell(
            borderRadius: BorderRadius.circular(22),
            onTap: name == null ? h._pick : () => h._push(_SettingsPage(host: h)),
            child: Padding(
              padding: const EdgeInsets.all(16),
              child: Row(children: [
                const _MiniFace(52),
                const SizedBox(width: 14),
                Expanded(
                  child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                    Text(name ?? tr('No Bib chosen', 'Bibi pole valitud', 'Биб не выбран'), style: TextStyle(fontSize: 18, fontWeight: FontWeight.w600, color: P.text)),
                    const SizedBox(height: 2),
                    Text(name == null ? tr('Tap to find it', 'Vajuta, et ta üles leida', 'Нажми, чтобы найти его') : tr('Brightness, sleep, night, name, what it notices', 'Heledus, uni, öö, nimi, mida ta märkab', 'Яркость, сон, ночь, имя, что он замечает'),
                        style: TextStyle(fontSize: 13, color: P.sub)),
                  ]),
                ),
                Ico('next', size: 20, color: P.faint),
              ]),
            ),
          ),
        ),
      ),
      _Group(tr('Look', 'Välimus', 'Вид'), [
        Padding(
          padding: const EdgeInsets.all(16),
          child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
            Text(tr('Theme', 'Teema', 'Тема'), style: TextStyle(fontSize: 15, color: P.text)),
            const SizedBox(height: 10),
            _Seg(
              options: [('system', tr('Auto', 'Auto', 'Авто')), ('light', tr('Light', 'Hele', 'Светлая')), ('dark', tr('Dark', 'Tume', 'Тёмная'))],
              icons: const ['auto', 'sun', 'moon'],
              value: appTheme.value,
              onPick: (v) {
                appTheme.value = v;
                h._call('setTheme', {'theme': v});
              },
            ),
            const SizedBox(height: 8),
            Text(tr('“Auto” follows the phone’s settings', '„Auto“ järgib telefoni seadeid', '«Авто» — как в настройках телефона'), style: TextStyle(fontSize: 12, color: P.faint)),
            const SizedBox(height: 18),
            Text(tr('Language', 'Keel', 'Язык'), style: TextStyle(fontSize: 15, color: P.text)),
            const SizedBox(height: 10),
            _Seg(options: [for (final l in languages.entries) (l.key, l.value)], value: appLang.value, onPick: h._setLang),
            const SizedBox(height: 8),
            // chosen while he is away, it reaches him on the next connection: say so, or he looks broken
            Text(h._linked ? tr('For the app and Bib', 'Äpile ja Bibile', 'Для приложения и Биба') : tr('Bib isn’t connected: it switches once it is', 'Bib pole ühendatud: ta vahetab keele, kui ühendub', 'Биб не на связи: переключится, когда подключится'),
                style: TextStyle(fontSize: 12, color: h._linked ? P.faint : P.accentText)),
          ]),
        ),
      ]),
      _Group(tr('Features', 'Võimalused', 'Возможности'), [
        _Row(
            icon: 'qr',
            tint: const Color(0xFF4FB8D8),
            title: tr('QR codes', 'QR-koodid', 'QR-коды'),
            sub: tr('Links, Wi-Fi and contacts on Bib’s screen', 'Lingid, Wi-Fi ja kontaktid Bibi ekraanil', 'Ссылки, Wi-Fi и контакты на экране Биба'),
            onTap: () => h._push(_QrPage(host: h))),
        _Row(
            icon: 'gallery',
            tint: const Color(0xFFE8A04F),
            title: tr('Gallery', 'Galerii', 'Галерея'),
            sub: tr('Photos on Bib, zoom in to read a page of text', 'Fotod Bibil, suurenda, et lugeda tekstilehte', 'Фото на Бибе, можно приблизить и прочитать страницу'),
            onTap: () => h._push(_GalleryPage(host: h))),
        _Row(
            icon: 'calendar',
            tint: const Color(0xFF5FA8E8),
            title: tr('Calendar', 'Kalender', 'Календарь'),
            sub: st['calendar'] == true
                ? tr('Your events on Bib', 'Sinu sündmused Bibil', 'Твои события на Бибе')
                : tr('Needs access to the calendar', 'Vajab ligipääsu kalendrile', 'Нужен доступ к календарю'),
            good: st['calendar'] == true,
            onTap: () => h._push(_CalendarPage(host: h))),
        _Row(
            icon: 'mic',
            title: tr('Ask', 'Küsi', 'Спросить'),
            sub: ask ? tr('Ready to listen', 'Valmis kuulama', 'Готов слушать') : (h._linked ? tr('No key for answers', 'Vastuste võti puudub', 'Нет ключа для ответов') : tr('I’ll check when Bib is connected', 'Kontrollin, kui Bib on ühendatud', 'Проверю, когда Биб на связи')),
            good: ask,
            onTap: h._openAsk),
        _Row(
            icon: 'camera',
            tint: const Color(0xFF6F96F2),
            title: tr('Camera', 'Kaamera', 'Камера'),
            sub: input == 1 ? tr('The shutter works', 'Päästik töötab', 'Затвор работает') : (input == 0 ? tr('Input needs turning on', 'Sisend tuleb sisse lülitada', 'Нужно включить ввод') : tr('I’ll check when Bib is connected', 'Kontrollin, kui Bib on ühendatud', 'Проверю, когда Биб на связи')),
            good: input == 1,
            bad: input == 0,
            onTap: h._openCamera),
        _Row(
            icon: 'note',
            tint: const Color(0xFFE0A630),
            title: tr('Notifications', 'Teavitused', 'Уведомления'),
            sub: st['forward'] == false ? tr('Don’t send', 'Ära saada', 'Не присылать') : (muted == 0 ? tr('All apps', 'Kõik äpid', 'Все приложения') : tr('Chosen apps', 'Valitud äpid', 'Выбранные приложения')),
            onTap: h._openNotes),
        _Row(
            icon: 'phone',
            tint: const Color(0xFF3FBF7F),
            title: tr('Phone calls', 'Telefonikõned', 'Звонки'),
            sub: st['calls'] == true ? tr('Silence or decline on Bib', 'Vaigista või keeldu Bibil', 'Без звука или отклонить на Бибе') : tr('Off', 'Väljas', 'Выключены'),
            good: st['calls'] == true,
            onTap: h._openCalls),
        _Row(
            icon: 'friend',
            tint: const Color(0xFFB27FE8),
            title: tr('Friend far away', 'Sõber kaugel', 'Друг далеко'),
            sub: st['farReady'] == true ? (peer ? tr('$friend is online', '$friend on võrgus', '$friend в сети') : tr('Waiting for the friend', 'Ootame sõpra', 'Ждём друга')) : tr('The Bibs haven’t met yet', 'Bibid pole veel tutvunud', 'Бибы ещё не знакомы'),
            good: peer,
            onTap: h._openFriend),
        _Row(
            icon: 'battery',
            tint: const Color(0xFF3FBF7F),
            title: tr('Battery', 'Aku', 'Батарея'),
            sub: pct >= 0 ? tr('$pct%${st['bibCharging'] == true ? ', charging' : ''}', '$pct%${st['bibCharging'] == true ? ', laeb' : ''}', '$pct%${st['bibCharging'] == true ? ', заряжается' : ''}') : tr('Shown when Bib is connected', 'Näitan, kui Bib on ühendatud', 'Покажу, когда Биб на связи'),
            onTap: () => h._push(_BatteryPage(host: h))),
      ]),
      _Group(tr('Permissions', 'Load', 'Разрешения'), [
        for (final n in h._needs(all: true)) Padding(padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 4), child: n),
      ]),
      _Group(tr('Updates', 'Uuendused', 'Обновления'), [
        _Row(
          icon: 'update',
          tint: P.sub,
          title: tr('App', 'Äpp', 'Приложение'),
          sub: newApp != null ? tr('${h.rel['appVersion']} → $newApp is out', '${h.rel['appVersion']} → saadaval $newApp', '${h.rel['appVersion']} → есть $newApp') : tr('${h.rel['appVersion'] ?? '—'}, the latest version', '${h.rel['appVersion'] ?? '—'}, uusim versioon', '${h.rel['appVersion'] ?? '—'} — последняя версия'),
          trailing: newApp != null ? _SmallPill(tr('Update', 'Uuenda', 'Обновить'), h._bibBusy ? null : h._updateApp) : null,
        ),
        _Row(
          icon: 'update',
          tint: P.sub,
          title: tr('${name ?? 'Bib'} firmware', 'Püsivara (${name ?? 'Bib'})', 'Прошивка ${name ?? 'Биба'}'),
          sub: onBib == null
              ? tr('Known when Bib is connected', 'Selgub, kui Bib on ühendatud', 'Узнаю, когда Биб на связи')
              : (newBib != null && _HomePageState._newer(newBib, onBib) ? tr('$onBib → $newBib is out', '$onBib → saadaval $newBib', '$onBib → есть $newBib') : tr('$onBib, the latest version', '$onBib, uusim versioon', '$onBib — последняя версия')),
          onTap: () => h._open(tr('Bib update', 'Bibi uuendus', 'Обновление Биба'), (_) => [_Section(title: tr('Firmware', 'Püsivara', 'Прошивка'), children: h._updateRows(h._state()))]),
        ),
      ]),
      if (name != null)
        Wrap(alignment: WrapAlignment.center, spacing: 8, children: [
          TextButton(onPressed: h._pick, child: Text(tr('Another Bib', 'Teine Bib', 'Другой Биб'))),
          TextButton(onPressed: h._forget, child: Text(tr('Forget $name', 'Unusta $name', 'Забыть $name'), style: TextStyle(color: P.bad))),
        ]),
      const SizedBox(height: 8),
      Center(child: Text(tr('Bib for Android · version ${h.rel['appVersion'] ?? ''}', 'Bib Androidile · versioon ${h.rel['appVersion'] ?? ''}', 'Биб для Android · версия ${h.rel['appVersion'] ?? ''}'), style: TextStyle(fontSize: 12, color: P.faint))),
    ]);
  }
}

// ---------- the manual: the common questions, then how Bib works ----------

List<(String, String)> get _faq => [
  (tr('The screen went dark: is Bib broken?', 'Ekraan kustus: kas Bib on katki?', 'Экран погас — Биб сломался?'),
      tr('No, it fell asleep: left alone for half a minute, the screen goes dark. Press any button or turn it face up. How long it waits is in Bib’s settings.', 'Ei, ta jäi magama: kui Bibi pool minutit ei puututa, ekraan kustub. Vajuta mõnda nuppu või keera ta ekraaniga üles. Ooteaja saab muuta Bibi seadetes.', 'Нет, он уснул: если Биба не трогать полминуты, экран гаснет. Нажми любую кнопку или переверни его экраном вверх. '
            'Сколько ждать до сна — в настройках Биба.')),
  (tr('How do I connect Bib to the phone?', 'Kuidas Bib telefoniga ühendada?', 'Как подключить Биба к телефону?'),
      tr('On the home screen tap “Find Bib” and pick it from the list. 6 digits appear on Bib and in Android’s window: check that they match, press Bib’s top button and “Pair” on the phone.', 'Vajuta avalehel „Leia Bib“ ja vali ta loendist. Bibil ja Androidi aknas ilmub 6 numbrit: kontrolli, et need kattuvad, vajuta Bibi ülemist nuppu ja telefonis „Seo“.', 'На главной нажми «Найти Биба» и выбери его в списке. На Бибе и в окне Android появятся 6 цифр: проверь, что они '
            'совпадают, нажми верхнюю кнопку Биба и «Создать пару» на телефоне.')),
  (tr('Why doesn’t the camera take photos?', 'Miks kaamera pilti ei tee?', 'Почему камера не снимает?'),
      tr('The phone has to see Bib as a tiny keyboard. Open the Bluetooth settings, tap the settings icon next to Bib and turn on “Input” (on Samsung: “Input device”). Then open the camera on the phone and “Camera” on Bib.', 'Telefon peab nägema Bibi väikese klaviatuurina. Ava Bluetoothi seaded, vajuta Bibi kõrval seadete ikooni ja lülita sisse „Sisend“ (Samsungil „Sisendseade“). Siis ava telefonis kaamera ja Bibil „Kaamera“.', 'Телефон должен видеть Биба как маленькую клавиатуру. Открой настройки Bluetooth, нажми значок настроек рядом с Бибом '
            'и включи «Ввод» (на Samsung — «Устройство ввода»). Потом открой камеру на телефоне и «Камеру» на Бибе.')),
  (tr('How do I introduce two Bibs?', 'Kuidas kaht Bibi tutvustada?', 'Как познакомить двух Бибов?'),
      tr('Open “Friend” on both Bibs, put them together and tap “Introduce”. Once is enough: after that they know each other nearby, and through the phones from afar.', 'Ava mõlemal Bibil „Sõber“, pane nad kokku ja vajuta „Tutvusta“. Seda on vaja ainult korra: edaspidi tunnevad nad teineteist lähedalt ja telefonide kaudu ka kaugelt.', 'На обоих Бибах открой «Друг», сложи их вместе и нажми «Познакомить». Это нужно один раз: потом они узнают друг друга '
            'рядом, а через телефоны — и издалека.')),
  (tr('“Ask” doesn’t answer', '„Küsi“ ei vasta', '«Спросить» не отвечает'),
      tr('After restarting the phone, open this app once. The phone needs internet. You can ask up to 20 questions a day.', 'Pärast telefoni taaskäivitamist ava see äpp korra. Telefonis peab olema internet. Päevas saab küsida kuni 20 küsimust.', 'После перезагрузки телефона открой это приложение один раз. На телефоне нужен интернет. В день можно задать до 20 вопросов.')),
  (tr('How long does a charge last?', 'Kui kaua laeng kestab?', 'На сколько хватает заряда?'),
      tr('It depends on how often the screen is lit. “Battery” shows what is left: Bib works it out from how it drained in the last hours. Power saving in Bib’s settings makes it last longer.', 'Oleneb sellest, kui tihti ekraan põleb. Järelejäänut näeb jaotises „Aku“: Bib arvutab selle viimaste tundide tühjenemise järgi. Energiasääst Bibi seadetes pikendab tööaega.', 'Зависит от того, как часто горит экран. Сколько осталось, видно в «Батарее»: Биб считает по тому, как разряжался '
            'последние часы. Энергосбережение в настройках Биба продлевает работу.')),
  (tr('How do I charge Bib?', 'Kuidas Bibi laadida?', 'Как зарядить Биба?'), tr('With a USB-C cable. It is happy on the charger but not fed by it: feeding is your job.', 'USB-C kaabliga. Laadijal on ta rõõmus, aga kõht täis ei saa: söötma pead ise.', 'Кабелем USB-C. На зарядке он радуется, но не наедается: кормить его нужно самому.')),
  (tr('How do I feed Bib?', 'Kuidas Bibi sööta?', 'Как покормить Биба?'), tr('Tap “Feed” on its page (swipe left on its face). Feed too often and it feels sick. “Stats” in the app shows how hungry it is.', 'Vajuta tema lehel „Sööda“ (tõmba näol vasakule). Liiga sagedase söötmise peale hakkab tal paha. Äpi „Näitajad“ näitab, kui näljane ta on.', 'Нажми «Кормить» на его странице (свайп влево по лицу). '
            'Если кормить слишком часто, ему станет плохо.')),
  (tr('How do I update Bib?', 'Kuidas Bibi uuendada?', 'Как обновить Биба?'),
      tr('When a new version is out, the app offers it by itself. Keep Bib close and don’t close the app while it is sending: it restarts by itself afterwards.', 'Kui ilmub uus versioon, pakub äpp seda ise. Hoia Bib lähedal ja ära sulge äppi, kuni saatmine käib: pärast taaskäivitub ta ise.', 'Когда выходит новая версия, приложение само предложит её. Держи Биба рядом и не закрывай приложение, пока идёт '
            'передача: потом он перезапустится сам.')),
];

class _Guide {
  const _Guide(this.title, this.icon, this.tint, this.parts, {this.buttons = false});
  final String title, icon;
  final Color tint;
  final List<(String, String)> parts; // (heading, text)
  final bool buttons; // with the drawing of the buttons and the swipes
}

List<_Guide> get _guides => [
  _Guide(tr('Buttons and gestures', 'Nupud ja žestid', 'Кнопки и жесты'), 'keys', _accent, [
    (tr('Top button: open, choose', 'Ülemine nupp: ava, vali', 'Верхняя кнопка — открыть, выбрать'), tr('From Bib’s face it opens the menu, in the menu an app, in an app it does the main thing: a photo, pause, start.', 'Bibi näolt avab menüü, menüüs äpi, äpis teeb peamist: pilt, paus, start.', 'С лица Биба открывает меню, в меню — приложение, в приложении делает главное: снимок, пауза, старт.')),
    (tr('Bottom button: back', 'Alumine nupp: tagasi', 'Нижняя кнопка — назад'), tr('Goes back one step. On Bib’s face, it says hello.', 'Viib sammu tagasi. Bibi näol ta tervitab.', 'Возвращает на шаг назад. На лице Биба — он здоровается.')),
    (tr('Swipe on Bib’s face', 'Tõmme Bibi näol', 'Свайп по лицу Биба'), tr('Up for the menu, down for settings, right for notifications, left for its page.', 'Üles menüü, alla seaded, paremale teavitused, vasakule tema leht.', 'Вверх — меню, вниз — настройки, вправо — уведомления, влево — его страница.')),
    (tr('Face down', 'Ekraaniga alla', 'Экраном вниз'), tr('Lay Bib face down and it sleeps. Turn it over or press a button to wake it.', 'Pane Bib ekraaniga alla ja ta uinub. Keera ümber või vajuta nuppu, et ta ärataks.', 'Положи Биба экраном вниз, и он уснёт. Переверни или нажми кнопку — проснётся.')),
    (tr('Shake or blow', 'Raputa või puhu', 'Встряхни или подуй'), tr('Shaking makes it dizzy, and if you blow on it, it squints.', 'Raputamisest käib tal pea ringi, ja kui puhud, kissitab ta silmi.', 'От тряски у него кружится голова, а если подуть — он зажмурится.')),
  ], buttons: true),
  _Guide(tr('Mood and care', 'Tuju ja hoolitsus', 'Настроение и забота'), 'mood', Color(0xFF3FBF7F), [
    (tr('Bib is alive', 'Bib on elus', 'Биб живой'), tr('It gets hungry and sleepy and needs fun, affection and walks. Its mood depends on these.', 'Tal on nälg, uni, lõbu, hellus ja jalutuskäigud. Nendest oleneb tema tuju.', 'У него есть голод, сон, веселье, ласка и прогулки. От них зависит, какое у него настроение.')),
    (tr('Feed it', 'Sööda teda', 'Корми его'), tr('Tap “Feed” on Bib’s page (swipe left on its face); “Stats” in the app shows how it is. The charger is not food: it only makes Bib happy. Unfed for long, it starves; fed without measure, it feels sick.', 'Vajuta „Sööda“ Bibi lehel (tõmba näol vasakule); äpi „Näitajad“ näitab, kuidas tal läheb. Laadimine pole toit: see teeb ta ainult rõõmsaks. Kui teda kaua ei sööda, on tal nälg; kui söödad mõõdutundetult, hakkab paha.', 'Нажми «Кормить» на странице Биба (свайп влево по лицу), а в приложении «Состояние» покажет, как он. Зарядка — не еда: на ней он только радуется. Если его долго '
            'не кормить, он голодает; если кормить без меры, ему станет плохо.')),
    (tr('Play and stroke', 'Mängi ja paita', 'Играй и гладь'), tr('Games cheer it up, and stroking the screen with a finger makes it happy. Left alone for long, it misses you.', 'Mängud teevad ta rõõmsaks, ja kui paitad sõrmega ekraani, on ta õnnelik. Kui teda kaua ei puututa, hakkab tal igav.', 'Игры веселят его, а если гладить экран пальцем, он радуется. Если его долго не трогать, он скучает.')),
    (tr('Take it for walks', 'Käi temaga jalutamas', 'Гуляй с ним'), tr('Bib counts steps: a walk with it in your pocket is care too.', 'Bib loeb samme: jalutuskäik, kui ta on taskus, on samuti hoolitsus.', 'Биб считает шаги: прогулка с ним в кармане — тоже забота.')),
    (tr('Its page', 'Tema leht', 'Его страница'), tr('Swipe left on Bib’s face to see what it is missing now.', 'Tõmba Bibi näol vasakule, et näha, millest tal praegu puudu on.', 'Свайп влево по лицу Биба покажет, чего ему сейчас не хватает.')),
  ]),
  _Guide(tr('Apps on Bib', 'Äpid Bibil', 'Приложения на Бибе'), 'apps', Color(0xFF6F96F2), [
    (tr('Menu', 'Menüü', 'Меню'), tr('Swipe up on Bib’s face or press the top button. Spin the list with a finger; the top button opens.', 'Tõmba Bibi näol üles või vajuta ülemist nuppu. Keri loendit sõrmega, ülemine nupp avab.', 'Свайп вверх по лицу Биба или верхняя кнопка. Крути список пальцем, верхняя кнопка открывает.')),
    (tr('Clock, weather, list', 'Kell, ilm, nimekiri', 'Часы, погода, список'), tr('Weather and lists come from this app.', 'Ilm ja nimekirjad tulevad sellest äpist.', 'Погода и списки приходят из этого приложения.')),
    (tr('Music and camera', 'Muusika ja kaamera', 'Музыка и камера'), tr('Music controls what is playing on the phone; the camera presses the phone’s shutter.', 'Muusika juhib telefonis mängivat, kaamera vajutab telefoni päästikut.', 'Музыка управляет тем, что играет на телефоне, камера нажимает затвор телефона.')),
    (tr('Ask', 'Küsi', 'Спросить'), tr('Hold a finger on the screen and ask a question: Bib answers.', 'Hoia sõrme ekraanil ja küsi: Bib vastab.', 'Держи палец на экране и задай вопрос — Биб ответит.')),
    (tr('Games', 'Mängud', 'Игры'), tr('Ball, maze, dice, tic-tac-toe, sea battle and more, alone or with a friend.', 'Pall, labürint, täringud, trips-traps-trull, laevad ja muud, üksi või sõbraga.', 'Шарик, лабиринт, кости, крестики-нолики, морской бой и другие — одному или с другом.')),
    (tr('Remote', 'Pult', 'Пульт'), tr('A touchpad for the computer: connect Bib to it over Bluetooth.', 'Arvuti puuteplaat: ühenda Bib arvutiga Bluetoothi kaudu.', 'Тачпад для компьютера: подключи Биба к компьютеру по Bluetooth.')),
    (tr('Bib’s settings', 'Bibi seaded', 'Настройки Биба'), tr('Swipe down: brightness, volume, torch, “Find phone”, Bluetooth and the pocket lock.', 'Tõmba alla: heledus, helitugevus, taskulamp, „Leia telefon“, Bluetooth ja taskulukk.', 'Свайп вниз: яркость, громкость, фонарик, «Где телефон», Bluetooth и блокировка в кармане.')),
  ]),
  _Guide(tr('A friend near and far', 'Sõber lähedal ja kaugel', 'Друг рядом и далеко'), 'friend', Color(0xFFB27FE8), [
    (tr('Introduce the Bibs', 'Tutvusta Bibid', 'Познакомь Бибов'), tr('Open “Friend” on both, put them together and tap “Introduce”. Once is enough.', 'Ava mõlemal „Sõber“, pane nad kokku ja vajuta „Tutvusta“. Piisab ühest korrast.', 'На обоих открой «Друг», сложи их вместе и нажми «Познакомить». Это нужно один раз.')),
    (tr('Near', 'Lähedal', 'Рядом'), tr('The Bibs notice each other by themselves, are glad to meet and pass feelings on.', 'Bibid märkavad teineteist ise, rõõmustavad kohtumise üle ja edastavad tundeid.', 'Бибы замечают друг друга сами, радуются встрече и передают чувства.')),
    (tr('Far', 'Kaugel', 'Далеко'), tr('Feelings and games go over the internet, through the phones. On Android this app does it, on iPhone Bib’s web page while it is open.', 'Tunded ja mängud liiguvad interneti kaudu, telefonide abil. Androidis teeb seda see äpp, iPhone’is Bibi veebileht, kuni see on avatud.', 'Чувства и игры идут через интернет, через телефоны. На Android работает это приложение, на iPhone — страница '
            'Биба, пока она открыта.')),
    (tr('Play together', 'Mängige koos', 'Играть вместе'), tr('Tic-tac-toe, rock paper scissors and sea battle with a friend, near or far.', 'Trips-traps-trull, kivi-paber-käärid ja laevad sõbraga, lähedal või kaugel.', 'Крестики-нолики, камень-ножницы-бумага и морской бой — с другом, рядом или далеко.')),
  ]),
];

class _ManualPage extends StatefulWidget {
  const _ManualPage();

  @override
  State<_ManualPage> createState() => _ManualPageState();
}

class _ManualPageState extends State<_ManualPage> {
  String q = '';
  int open = 0; // the question shown open; -1 none

  @override
  Widget build(BuildContext context) {
    final query = q.trim().toLowerCase();
    bool has(String s) => query.isEmpty || s.toLowerCase().contains(query);
    final faq = [for (final (i, f) in _faq.indexed) if (has('${f.$1} ${f.$2}')) (i, f)];
    final guides = [for (final g in _guides) if (has('${g.title} ${g.parts.map((p) => '${p.$1} ${p.$2}').join(' ')}')) g];
    return Scaffold(
      appBar: AppBar(leading: const _Back(), title: Text(tr('Guide', 'Juhend', 'Инструкция'))),
      body: ListView(padding: const EdgeInsets.fromLTRB(18, 4, 18, 32), children: [
        Container(
          height: 48,
          padding: const EdgeInsets.symmetric(horizontal: 16),
          decoration: BoxDecoration(color: P.card, borderRadius: BorderRadius.circular(16), border: Border.all(color: P.line)),
          child: Row(children: [
            Ico('search', size: 20, color: P.sub),
            const SizedBox(width: 10),
            Expanded(
              child: TextField(
                onChanged: (v) => setState(() => q = v),
                style: TextStyle(fontSize: 15, color: P.text),
                decoration: InputDecoration.collapsed(hintText: tr('What happened?', 'Mis juhtus?', 'Что случилось?'), hintStyle: TextStyle(color: P.faint)),
              ),
            ),
          ]),
        ),
        const SizedBox(height: 22),
        if (faq.isNotEmpty)
          _Group(tr('Common questions', 'Korduma kippuvad küsimused', 'Частые вопросы'), [
            for (final (i, f) in faq)
              _FaqItem(q: f.$1, a: f.$2, open: open == i || query.isNotEmpty, onTap: () => setState(() => open = open == i ? -1 : i)),
          ]),
        if (guides.isNotEmpty) ...[
          Padding(
            padding: const EdgeInsets.only(left: 4, bottom: 8),
            child: Text(tr('How Bib works', 'Kuidas Bib töötab', 'Как устроен Биб'), style: TextStyle(fontSize: 13, fontWeight: FontWeight.w600, color: P.sub)),
          ),
          GridView.count(
            crossAxisCount: 2,
            shrinkWrap: true,
            physics: const NeverScrollableScrollPhysics(),
            mainAxisSpacing: 12,
            crossAxisSpacing: 12,
            childAspectRatio: 1.15,
            children: [for (final g in guides) _GuideCard(g)],
          ),
        ],
        if (faq.isEmpty && guides.isEmpty) Text(tr('Nothing found. Try other words.', 'Midagi ei leitud. Proovi teisi sõnu.', 'Ничего не нашлось. Попробуй другими словами.'), style: TextStyle(color: P.sub)),
      ]),
    );
  }
}

class _FaqItem extends StatelessWidget {
  const _FaqItem({required this.q, required this.a, required this.open, required this.onTap});
  final String q, a;
  final bool open;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) => InkWell(
        onTap: onTap,
        child: Container(
          padding: const EdgeInsets.all(16),
          decoration: open
              ? BoxDecoration(
                  gradient: LinearGradient(
                      begin: Alignment.topCenter, end: Alignment.bottomCenter, colors: [_accent.withAlpha(P.dark ? 26 : 18), _accent.withAlpha(0)]))
              : null,
          child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
            Row(children: [
              Expanded(child: Text(q, style: TextStyle(fontSize: 15.5, fontWeight: open ? FontWeight.w600 : FontWeight.w400, color: P.text))),
              const SizedBox(width: 12),
              Ico(open ? 'up' : 'down', size: 18, color: P.faint),
            ]),
            if (open) Padding(padding: const EdgeInsets.only(top: 10), child: Text(a, style: TextStyle(fontSize: 15, height: 1.5, color: P.sub))),
          ]),
        ),
      );
}

class _GuideCard extends StatelessWidget {
  const _GuideCard(this.g);
  final _Guide g;

  @override
  Widget build(BuildContext context) => Material(
        color: Colors.transparent,
        child: Ink(
          decoration: BoxDecoration(
            borderRadius: BorderRadius.circular(22),
            border: Border.all(color: P.line),
            gradient: LinearGradient(
                begin: Alignment.topLeft,
                end: Alignment.bottomRight,
                colors: [Color.alphaBlend(g.tint.withAlpha(P.dark ? 40 : 30), P.card), P.card]),
          ),
          child: InkWell(
            borderRadius: BorderRadius.circular(22),
            onTap: () => Navigator.push(context, MaterialPageRoute(builder: (_) => _GuidePage(g))),
            child: Padding(
              padding: const EdgeInsets.all(16),
              child: Column(crossAxisAlignment: CrossAxisAlignment.start, mainAxisAlignment: MainAxisAlignment.spaceBetween, children: [
                Container(
                  width: 52,
                  height: 52,
                  decoration: BoxDecoration(color: g.tint.withAlpha(P.dark ? 46 : 34), borderRadius: BorderRadius.circular(15)),
                  child: Center(child: Ico(g.icon, size: 32, color: g.tint)),
                ),
                Text(g.title, style: TextStyle(fontSize: 16, fontWeight: FontWeight.w600, height: 1.25, color: P.text)),
              ]),
            ),
          ),
        ),
      );
}

class _GuidePage extends StatelessWidget {
  const _GuidePage(this.g);
  final _Guide g;

  @override
  Widget build(BuildContext context) => Scaffold(
        appBar: AppBar(leading: const _Back(), title: Text(g.title)),
        body: ListView(padding: const EdgeInsets.fromLTRB(18, 4, 18, 32), children: [
          if (g.buttons) const _Buttons() else _Big(g.icon, g.tint),
          for (final (head, text) in g.parts)
            Padding(
              padding: const EdgeInsets.only(bottom: 18),
              child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                Text(head, style: TextStyle(fontSize: 16, fontWeight: FontWeight.w600, color: P.text)),
                const SizedBox(height: 4),
                Text(text, style: TextStyle(fontSize: 15, height: 1.5, color: P.sub)),
              ]),
            ),
        ]),
      );
}

/// The case round the face and its keys where the real one has them (Waveshare's drawing, USB-C down):
/// a long one at half past one (top, PWR), a short one at about half past four (bottom, BOOT), both pills along the rim.
class _KeysPainter extends CustomPainter {
  _KeysPainter({required this.top, required this.bottom, required this.rim, required this.port});
  final Color top, bottom, rim, port;
  static const cx = 145.0, cy = 118.0, r = 109.0; // the case's centre and its outer edge

  @override
  void paint(Canvas c, Size size) {
    void key(double deg, double length, Color color) {
      c.save();
      c.translate(cx, cy);
      c.rotate(deg * pi / 180);
      c.drawRRect(RRect.fromRectAndRadius(Rect.fromCenter(center: const Offset(0, -r - 1), width: length, height: 16), const Radius.circular(8)),
          Paint()..color = color);
      c.restore();
    }

    key(45, 40, top);
    key(128, 24, bottom);
    c.drawCircle(const Offset(cx, cy), r, Paint()..color = rim);
    c.drawRRect(RRect.fromRectAndRadius(Rect.fromCenter(center: const Offset(cx, cy + r - 3), width: 20, height: 5), const Radius.circular(2.5)),
        Paint()..color = port); // USB-C, at the bottom
  }

  @override
  bool shouldRepaint(_KeysPainter old) => old.top != top || old.bottom != bottom || old.rim != rim || old.port != port;
}

/// The keychain drawn with its two buttons, and the four swipes round its face.
class _Buttons extends StatelessWidget {
  const _Buttons();

  @override
  Widget build(BuildContext context) {
    Widget badge(String n, Color bg, Color fg) => Container(
          width: 26,
          height: 26,
          decoration: BoxDecoration(color: bg, shape: BoxShape.circle),
          child: Center(child: Text(n, style: TextStyle(fontSize: 14, fontWeight: FontWeight.w700, color: fg))),
        );
    Widget swipe(String icon, String label) => Column(mainAxisSize: MainAxisSize.min, children: [
          Ico(icon, size: 22, color: P.accentText),
          const SizedBox(height: 2),
          Text(label, style: TextStyle(fontSize: 13, color: P.sub)),
        ]);
    final darkKey = P.dark ? const Color(0xFF8A857E) : const Color(0xFF3A3733);
    return Column(children: [
      Container(
        margin: const EdgeInsets.only(bottom: 18),
        padding: const EdgeInsets.symmetric(vertical: 18),
        decoration: BoxDecoration(color: P.card, borderRadius: BorderRadius.circular(24), border: Border.all(color: P.line)),
        child: Center(
          child: SizedBox(
            width: 290,
            height: 236,
            child: Stack(children: [
              Positioned.fill(child: CustomPaint(painter: _KeysPainter(top: _accent, bottom: darkKey, rim: P.chip, port: P.line))),
              const Positioned(left: 45, top: 18, child: _MiniFace(200)),
              for (final (n, deg, bg, fg) in [('1', 45.0, _accent, _onAccent), ('2', 128.0, darkKey, Colors.white)])
                Positioned(
                  left: _KeysPainter.cx + 142 * sin(deg * pi / 180) - 13,
                  top: _KeysPainter.cy - 142 * cos(deg * pi / 180) - 13,
                  child: badge(n, bg, fg),
                ),
            ]),
          ),
        ),
      ),
      Container(
        margin: const EdgeInsets.only(bottom: 22),
        padding: const EdgeInsets.all(16),
        decoration: BoxDecoration(
          borderRadius: BorderRadius.circular(24),
          border: Border.all(color: P.line),
          gradient: LinearGradient(begin: Alignment.topLeft, end: Alignment.bottomRight, colors: [P.card, Color.alphaBlend(_accent.withAlpha(14), P.card)]),
        ),
        child: Column(children: [
          Text(tr('Swipe on Bib’s face', 'Tõmba sõrmega üle Bibi näo', 'Проведи пальцем по лицу Биба'), style: TextStyle(fontSize: 16, fontWeight: FontWeight.w600, color: P.text)),
          const SizedBox(height: 12),
          swipe('up', tr('Menu', 'Menüü', 'Меню')),
          const SizedBox(height: 8),
          Row(mainAxisAlignment: MainAxisAlignment.center, children: [
            SizedBox(width: 92, child: swipe('back', tr('Its page', 'Tema leht', 'Его страница'))),
            const _MiniFace(96),
            SizedBox(width: 92, child: swipe('next', tr('Notifications', 'Teavitused', 'Уведомления'))),
          ]),
          const SizedBox(height: 8),
          swipe('down', tr('Settings', 'Seaded', 'Настройки')),
        ]),
      ),
      Row(children: [
        badge('1', _accent, _onAccent),
        const SizedBox(width: 10),
        Text(tr('top', 'ülemine', 'верхняя'), style: TextStyle(color: P.sub)),
        const SizedBox(width: 22),
        badge('2', darkKey, Colors.white),
        const SizedBox(width: 10),
        Text(tr('bottom', 'alumine', 'нижняя'), style: TextStyle(color: P.sub)),
      ]),
      const SizedBox(height: 18),
    ]);
  }
}
