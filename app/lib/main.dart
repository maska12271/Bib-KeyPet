// Pip's app: the link to the keychain. The link itself is native (Android: PipLink, PipService, PipNotifications)
// so it keeps going with the screen closed; this screen picks the keychain, asks for the permissions and shows how
// it is going. Channels: "pip/link" (methods), "pip/events" (status, keychains found, Pip's lines).
import 'dart:async';
import 'dart:convert';
import 'dart:math';

import 'package:flutter/material.dart';
import 'package:flutter/scheduler.dart';
import 'package:flutter/services.dart';

const _link = MethodChannel('pip/link');
const _events = EventChannel('pip/events');

const _accent = Color(0xFFFF5A1F); // Pip's orange («Приборка»)
const _good = Color(0xFF34C759);
const _bg = Color(0xFF09090A);
const _panel = Color(0xFF131315);

void main() => runApp(const PipApp());

class PipApp extends StatelessWidget {
  const PipApp({super.key});

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      title: 'Пип',
      debugShowCheckedModeBanner: false,
      theme: ThemeData(
        brightness: Brightness.dark,
        scaffoldBackgroundColor: _bg,
        colorScheme: const ColorScheme.dark(primary: _accent, secondary: _accent, surface: _panel),
        // the empty part of a bar: by default it is the secondary colour, the same orange as the filled part
        progressIndicatorTheme: const ProgressIndicatorThemeData(linearTrackColor: Color(0xFF3A3A3E), linearMinHeight: 6),
        cardTheme: CardThemeData(
          color: _panel,
          margin: const EdgeInsets.only(bottom: 14),
          shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(18)),
        ),
      ),
      home: const HomePage(),
    );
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
  final todo = ValueNotifier<List<Map<String, dynamic>>>([]); // «Список»: [{name, items}], also ticked on Pip
  final pip = ValueNotifier<Map<String, dynamic>?>(null); // Pip's own settings, null while it has not said
  String? offeredApp; // versions already offered in a window since the app was opened
  String? offeredPip;
  bool asking = false;
  StreamSubscription? sub;
  void Function(void Function())? sheetSet; // the open picker's setState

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
    final p = st['pip'];
    pip.value = p is Map ? Map<String, dynamic>.from(p) : null;
  }

  @override
  void dispose() {
    sub?.cancel();
    super.dispose();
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
    final inst = (up['install'] as num?)?.toInt() ?? 0;
    final note = up['note'] as String? ?? '';
    final file = up['file'] as String?;
    final onPip = (up['pip'] as String?)?.split(' ').first;
    final newest = rel['firmwareNew'] as String?;
    final loading = rel['firmwareLoading'] == true;
    final offer = newest != null && onPip != null && _newer(newest, onPip);
    final error = rel['error'] as String? ?? '';
    final waits = _appBusy; // installing the app closes it: Pip's update would break half-way
    return [
      Text('Сейчас на брелоке: ${up['pip'] ?? '—'}', style: const TextStyle(color: Colors.white70)),
      if (newest != null)
        Text(onPip != null && !offer ? 'Это последняя версия' : 'Последняя версия: $newest',
            style: TextStyle(color: offer ? _accent : Colors.white54)),
      if (offer) _Notes(_newerNotes(rel['firmwareNotes'], onPip)),
      if (loading) const Padding(padding: EdgeInsets.only(top: 8), child: Text('Скачиваю прошивку…')),
      if (error.isNotEmpty) Text(error, style: const TextStyle(color: _accent)),
      if (waits && !busy) const Text('Сначала обновится приложение.', style: TextStyle(color: Colors.white54)),
      if (offer && !busy && !loading)
        Padding(
          padding: const EdgeInsets.only(top: 8),
          child: FilledButton(
              onPressed: state == 'on' && !waits ? () => _call('updatePip') : null, child: Text('Обновить Пипа до $newest')),
        ),
      if (file != null && (busy || note.isNotEmpty)) Text('Ставится версия: $file', style: const TextStyle(color: Colors.white38)),
      if (busy || stage == 'done') ...[
        const SizedBox(height: 10),
        _step('Передача на брелок', stage == 'starting' ? null : pct),
        const SizedBox(height: 10),
        _step('Установка на брелоке', stage == 'installing' || stage == 'done' ? inst : 0),
        const SizedBox(height: 6),
        if (busy) const Text('Держи брелок рядом и не закрывай приложение.', style: TextStyle(color: Colors.white38, fontSize: 12)),
      ],
      if (note.isNotEmpty)
        Padding(
          padding: const EdgeInsets.only(top: 6),
          child: Text(note, style: TextStyle(color: stage == 'done' ? _good : _accent)),
        ),
      Row(children: [
        TextButton(onPressed: busy ? null : () => _call('pickFirmware'), child: const Text('Из файла')),
        TextButton(onPressed: rel['checking'] == true ? null : () => _call('checkReleases'), child: const Text('Проверить')),
        const Spacer(),
        if (busy && stage != 'installing') TextButton(onPressed: () => _call('cancelUpdate'), child: const Text('Отменить')),
        if (!busy && file != null && stage != 'done')
          FilledButton(onPressed: state == 'on' && !waits ? () => _call('startUpdate') : null, child: const Text('Обновить')),
      ]),
    ];
  }

  // the friend far away (PipFar): nothing to type, the two Pips swap a secret when introduced
  List<Widget> _farRows(String state) {
    const dim = TextStyle(color: Colors.white54);
    const how = 'на обоих брелоках открой «Друг», сложи их и нажми «Познакомить». Телефоны для этого не нужны.';
    if (st['farReady'] != true) {
      if (state != 'on') return [const Text('Появится, когда брелок на связи.', style: dim)];
      if (st['farCapable'] == false) return [const Text('Нужна новая прошивка брелока.', style: dim)];
      return [
        Text(
          st['farFriend'] == true
              ? 'Чтобы связь работала и издалека, познакомьте брелоки ещё раз: сначала «забыть» на обоих, потом $how'
              : 'Чувства и игры, когда друг не рядом. Нужно один раз познакомить брелоки: $how',
          style: const TextStyle(color: Colors.white70),
        ),
      ];
    }
    final (text, color) = switch (st['farState'] as String? ?? 'off') {
      'peer' => ('друг в сети', _good),
      'on' => ('на связи с сервером, друга пока нет', Colors.white54),
      'connecting' => ('подключаюсь к серверу…', _accent),
      _ => (state == 'on' ? 'не подключено' : 'заработает, когда брелок на связи', Colors.white54),
    };
    return [
      Text(text, style: TextStyle(color: color, fontSize: 16)),
      const SizedBox(height: 6),
      const Text('Когда друг не рядом, чувства и игры идут через интернет. Настраивать ничего не нужно.', style: dim),
    ];
  }

  List<Widget> _nightRows(String state) {
    final n = (st['night'] as List?)?.map((e) => (e as num).toInt()).toList();
    if (n == null) {
      return [Text(state == 'on' ? 'Читаю настройку с брелока…' : 'Настраивается, когда брелок на связи.',
          style: const TextStyle(color: Colors.white54))];
    }
    final on = n[0] != 0, from = n[1], to = n[2];
    Future<void> set(bool on, int from, int to) async {
      final s = await _call('night', {'on': on, 'from': from, 'to': to});
      if (s is Map) setState(() => st = Map<String, dynamic>.from(s));
    }

    Widget hour(String label, int value, void Function(int) pick) => Expanded(
          child: Row(children: [
            Text(label, style: const TextStyle(color: Colors.white70)),
            const SizedBox(width: 12),
            DropdownButton<int>(
              value: value,
              menuMaxHeight: 320,
              items: [
                for (var h = 0; h < 24; h++) DropdownMenuItem(value: h, child: Text('${h.toString().padLeft(2, '0')}:00')),
              ],
              onChanged: (h) => h == null ? null : pick(h),
            ),
          ]),
        );

    return [
      SwitchListTile(
        contentPadding: EdgeInsets.zero,
        value: on,
        onChanged: (v) => set(v, from, to),
        title: const Text('Включать ночью'),
        subtitle: const Text('Экран тусклый, звуки выключены, уведомления не всплывают, но сохраняются.',
            style: TextStyle(color: Colors.white54)),
      ),
      Row(children: [
        hour('С', from, (h) => set(on, h, to)),
        hour('До', to, (h) => set(on, from, h)),
      ]),
      if (from == to)
        const Text('Начало и конец совпадают: ночной режим не включится.', style: TextStyle(color: _accent, fontSize: 12)),
    ];
  }

  String? get _onPip => (up['pip'] as String?)?.split(' ').first;
  bool get _appBusy => (rel['appStage'] as String? ?? 'none') != 'none';
  bool get _pipHasNew {
    final newest = rel['firmwareNew'] as String?, have = _onPip;
    return newest != null && have != null && _newer(newest, have);
  }
  bool get _pipBusy => const ['starting', 'sending', 'installing'].contains(up['stage']) || rel['firmwareLoading'] == true;
  bool get _pipUpdateOnTop => _pipBusy || (up['stage'] == 'done' && up['pip'] == null); // until it is back

  /// The lines of every version newer than the one here.
  static List<String> _newerNotes(dynamic notes, String? have) => [
        if (notes is List)
          for (final e in notes)
            if (have == null || _newer((e as Map)['version'] as String, have))
              for (final line in (e as Map)['new'] as List) line as String,
      ];

  void _offerLater() => WidgetsBinding.instance.addPostFrameCallback((_) => _offer());

  /// A new version of the app, or of Pip's firmware: a window as soon as it is known, once; "Позже" skips it. With
  /// both, the app goes first and Pip follows by itself when the new app is open.
  Future<void> _offer() async {
    if (asking || !mounted) return;
    final app = rel['appNew'] as String?;
    if (app != null && offeredApp != app && !_appBusy && !_pipBusy) {
      offeredApp = app;
      final then = _pipHasNew;
      final go = await _ask('Новая версия приложения $app', [
        ..._newerNotes(rel['appNotes'], rel['appVersion'] as String?),
        if (then) 'Потом обновится и ${st['name'] ?? 'Пип'}: открой приложение снова, дальше само.',
      ]);
      if (go) {
        _call('updateApp', {'thenPip': then}); // the app restarts: nothing else to offer now
      } else {
        _offerLater();
      }
      return;
    }
    if (_appBusy) return; // Pip waits for the app
    if (rel['pipNow'] == true && st['state'] == 'on' && _pipHasNew && !_pipBusy) {
      rel['pipNow'] = false;
      offeredPip = '${st['name'] ?? 'Пипа'} ${rel['firmwareNew']}';
      _call('updatePip'); // agreed to before the app was updated
      return;
    }
    final newest = rel['firmwareNew'] as String?;
    final have = _onPip;
    final name = st['name'] as String? ?? 'Пипа';
    if (st['state'] == 'on' && newest != null && have != null && !_pipBusy && _newer(newest, have) && offeredPip != '$name $newest') {
      offeredPip = '$name $newest';
      final go = await _ask('Новая прошивка для $name: $newest', _newerNotes(rel['firmwareNotes'], have));
      if (go) _call('updatePip');
    }
  }

  Future<bool> _ask(String title, List<String> notes) async {
    asking = true;
    final go = await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        backgroundColor: _panel,
        title: Text(title, style: const TextStyle(fontSize: 20)),
        content: SingleChildScrollView(child: _Notes(notes)),
        actions: [
          TextButton(onPressed: () => Navigator.pop(ctx, false), child: const Text('Позже')),
          FilledButton(onPressed: () => Navigator.pop(ctx, true), child: const Text('Обновить')),
        ],
      ),
    );
    asking = false;
    return go == true;
  }

  /// The lines on a card: each list and how many of its lines are left.
  String _listsLine() {
    final lists = todo.value;
    if (lists.every((l) => (l['items'] as List).isEmpty) && lists.length < 2) {
      return 'Дела или покупки: напиши здесь, отмечай на брелоке или тут.';
    }
    return [
      for (final l in lists)
        '${l['name']}: осталось ${(l['items'] as List).where((i) => (i as Map)['done'] != true).length} из ${(l['items'] as List).length}',
    ].join('\n');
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
    return _Section(title: 'Новая версия приложения', children: [
      Text('Доступна ${rel['appNew']}, у тебя ${rel['appVersion']}.'),
      _Notes(_newerNotes(rel['appNotes'], rel['appVersion'] as String?)),
      const SizedBox(height: 8),
      if (stage == 'loading') _step('Скачиваю', (rel['appPercent'] as num?)?.toInt() ?? 0),
      if (stage == 'installing') const Text('Подтверди установку в окне Android.', style: TextStyle(color: Colors.white70)),
      if (note.isNotEmpty) Text(note, style: const TextStyle(color: _accent)),
      if (stage != 'loading')
        Align(
          alignment: Alignment.centerRight,
          child: FilledButton(
              onPressed: _pipBusy ? null : () => _call('updateApp', {'thenPip': _pipHasNew}),
              child: Text(_pipBusy ? 'Сначала закончится обновление Пипа' : 'Обновить приложение')),
        ),
    ]);
  }

  /// One step of the update: its name, the exact percentage, a bar (null: not started yet, still connecting).
  Widget _step(String name, int? pct) => Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
        Row(children: [
          Expanded(child: Text(name, style: const TextStyle(color: Colors.white70))),
          Text('${pct ?? 0}%', style: const TextStyle(fontFeatures: [FontFeature.tabularFigures()])),
        ]),
        const SizedBox(height: 4),
        LinearProgressIndicator(value: pct == null ? null : pct / 100, color: (pct ?? 0) >= 100 ? _good : null),
      ]);

  String _townLine(Map<String, dynamic> c) {
    final at = (c['at'] as num?)?.toInt() ?? 0;
    final text = c['text'] as String? ?? '';
    if (at == 0 || text.isEmpty) return 'загружается…';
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
    await _weather('addCity', {'name': city['name'], 'lat': city['lat'], 'lon': city['lon']});
  }

  List<Widget> _weatherRows() {
    final cities = [for (final c in (st['cities'] as List?) ?? const []) Map<String, dynamic>.from(c as Map)];
    final error = st['weatherError'] as String?;
    return [
      if (cities.isEmpty) const Text('Выбери город, и Пип покажет погоду', style: TextStyle(color: Colors.white54)),
      for (final (i, c) in cities.indexed)
        Row(children: [
          Expanded(
            child: Padding(
              padding: const EdgeInsets.symmetric(vertical: 4),
              child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                Text(c['name'] as String, style: const TextStyle(fontSize: 16)),
                Text(_townLine(c), style: const TextStyle(color: Colors.white54, fontSize: 13)),
              ]),
            ),
          ),
          IconButton(tooltip: 'Убрать', icon: const Icon(Icons.close, size: 20), onPressed: () => _weather('removeCity', {'index': i})),
        ]),
      if (error != null) Text(error, style: const TextStyle(color: _accent, fontSize: 13)),
      Row(children: [
        if (cities.length < 3) TextButton(onPressed: _pickCity, child: const Text('Добавить город')),
        const Spacer(),
        if (cities.isNotEmpty) IconButton(tooltip: 'Обновить', icon: const Icon(Icons.refresh), onPressed: () => _weather('weatherRefresh')),
      ]),
      if (cities.length > 1)
        const Text('На брелоке города листаются свайпом в сторону.', style: TextStyle(color: Colors.white38, fontSize: 12)),
      const Text('Прогноз: Open-Meteo.com (CC BY 4.0). Отправляются только координаты выбранных городов.',
          style: TextStyle(color: Colors.white30, fontSize: 11)),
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
      backgroundColor: _panel,
      showDragHandle: true,
      builder: (ctx) => StatefulBuilder(builder: (ctx, set) {
        sheetSet = set;
        final list = found.values.toList()..sort((a, b) => (b['rssi'] as int).compareTo(a['rssi'] as int));
        return SafeArea(
          child: Padding(
            padding: const EdgeInsets.fromLTRB(20, 0, 20, 20),
            child: Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.start, children: [
              Row(children: [
                const Text('Брелоки рядом', style: TextStyle(fontSize: 20, fontWeight: FontWeight.w600)),
                const Spacer(),
                if (scanning) const SizedBox(width: 18, height: 18, child: CircularProgressIndicator(strokeWidth: 2)),
              ]),
              const SizedBox(height: 6),
              const Text('Пип называется так, как его назвали (Boba, Biba…) или «Pip».',
                  style: TextStyle(color: Colors.white60)),
              const SizedBox(height: 12),
              if (list.isEmpty && !scanning) const Text('Никого не нашлось. Брелок рядом, не спит, и Bluetooth на нём включён?'),
              ConstrainedBox(
                constraints: const BoxConstraints(maxHeight: 360),
                child: ListView(shrinkWrap: true, children: [
                  for (final d in list)
                    ListTile(
                      contentPadding: EdgeInsets.zero,
                      leading: const Icon(Icons.bluetooth),
                      title: Text(d['name'] as String),
                      subtitle: Text('${d['address']} · ${d['rssi']} дБм', style: const TextStyle(color: Colors.white38)),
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
                  child: Text('Забыть ${st['name']}'),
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
        backgroundColor: _panel,
        title: Text('Забыть $name?'),
        content: const Text('Приложение перестанет с ним связываться. Чтобы убрать и пару, забудь брелок ещё и в настройках '
            'Bluetooth телефона.'),
        actions: [
          TextButton(onPressed: () => Navigator.pop(ctx, false), child: const Text('Отмена')),
          FilledButton(onPressed: () => Navigator.pop(ctx, true), child: const Text('Забыть')),
        ],
      ),
    );
    if (yes != true) return;
    final s = await _call('forget');
    if (s is Map) _status(s);
  }

  @override
  Widget build(BuildContext context) {
    final name = st['name'] as String?;
    final state = st['state'] as String? ?? 'off';
    final (stateText, stateColor) = switch (state) {
      'on' => ('на связи', _good),
      'connecting' => ('ищу…', _accent),
      'pairing' => ('подтверди код', _accent),
      'pairfail' => ('пара не получилась', _accent),
      'old' => ('нужна новая прошивка', _accent),
      _ => ('не подключён', Colors.white38),
    };
    return Scaffold(
      body: SafeArea(
        child: ListView(padding: const EdgeInsets.all(18), children: [
          Row(crossAxisAlignment: CrossAxisAlignment.end, children: [
            const Text('Пип', style: TextStyle(fontSize: 34, fontWeight: FontWeight.w700)),
            const SizedBox(width: 10),
            Padding(
              padding: const EdgeInsets.only(bottom: 6),
              child: Text('СВЯЗЬ С БРЕЛОКОМ', style: TextStyle(color: Colors.white54, fontSize: 12, letterSpacing: 1.2)),
            ),
          ]),
          const SizedBox(height: 18),
          if (!supported)
            const Card(
              child: Padding(
                padding: EdgeInsets.all(18),
                child: Text('На этом телефоне приложение пока не умеет связываться с брелоком: сейчас это только Android.'),
              ),
            ),
          if (rel['appNew'] != null) _appUpdate(),
          Card(
            child: Padding(
              padding: const EdgeInsets.all(18),
              child: Row(children: [
                _Eyes(on: state == 'on'),
                const SizedBox(width: 14),
                Expanded(
                  child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                    Text(name ?? 'Брелок не выбран', style: const TextStyle(fontSize: 20, fontWeight: FontWeight.w600)),
                    const SizedBox(height: 4),
                    if (name != null)
                      Row(children: [
                        Container(width: 9, height: 9, decoration: BoxDecoration(color: stateColor, shape: BoxShape.circle)),
                        const SizedBox(width: 6),
                        Text(stateText, style: TextStyle(color: stateColor)),
                      ]),
                    if (state == 'on' && ((st['pipBattery'] as num?)?.toInt() ?? -1) >= 0)
                      Padding(
                        padding: const EdgeInsets.only(top: 6),
                        child: _Battery(percent: (st['pipBattery'] as num).toInt(), charging: st['pipCharging'] == true),
                      ),
                  ]),
                ),
                FilledButton.tonal(onPressed: _pick, child: Text(name == null ? 'Найти' : 'Сменить')),
              ]),
            ),
          ),
          if (name != null)
            Padding(
              padding: const EdgeInsets.only(bottom: 14),
              child: FilledButton.tonalIcon(
                onPressed: state == 'on'
                    ? () async {
                        final s = await _call('findPip', {'on': st['pipFinding'] != true});
                        if (s is Map) setState(() => st = Map<String, dynamic>.from(s));
                      }
                    : null,
                icon: Icon(st['pipFinding'] == true ? Icons.stop : Icons.notifications_active),
                label: Text(st['pipFinding'] == true ? '$name звенит — остановить' : 'Найти $name'),
              ),
            ),
          if (_pipUpdateOnTop) _Section(title: 'Обновление Пипа', children: _updateRows(state)),
          if (state == 'pairing' || state == 'pairfail')
            Card(
              child: Padding(
                padding: const EdgeInsets.all(18),
                child: Text(state == 'pairing'
                    ? 'Сверь 6 цифр: на брелоке и в окне Android они должны совпадать. Потом нажми верхнюю кнопку '
                        'брелока и «Создать пару» здесь.'
                    : 'Забудь брелок в настройках Bluetooth телефона. На брелоке: свайп вниз по Пипу, подержи кнопку Bluetooth '
                        'и нажми «забыть всё». Потом выбери его здесь снова.'),
              ),
            ),
          _Section(title: 'Разрешения', children: [
            _Need(
              done: st['bluetooth'] == true && st['notify'] == true,
              title: 'Bluetooth',
              note: 'Найти брелок и держать с ним связь',
              action: 'Разрешить',
              onTap: () => _call('permissions'),
            ),
            _Need(
              done: st['access'] == true,
              title: 'Доступ к уведомлениям',
              note: 'Чтобы показывать уведомления телефона на Пипе',
              action: 'Открыть',
              onTap: () => _call('notificationAccess'),
            ),
            _Need(
              done: st['mic'] == true,
              title: 'Распознавание речи',
              note: 'Чтобы понимать, что ты говоришь Пипу в «Спросить». Записывает сам Пип, не телефон',
              action: 'Разрешить',
              onTap: () => _call('micPermission'),
            ),
            _Need(
              done: st['battery'] == true,
              title: 'Работа в фоне',
              note: 'Чтобы Android не отключал связь, когда приложение закрыто',
              action: 'Разрешить',
              onTap: () => _call('battery'),
            ),
          ]),
          if (st['askBuilt'] == true)
            _Section(title: 'Спросить', children: [
              _AskPassword(
                saved: st['askSet'] == true,
                save: (p) async {
                  final s = await _call('askPassword', {'password': p});
                  if (s is Map) setState(() => st = Map<String, dynamic>.from(s));
                },
              ),
            ]),
          if (name != null)
            _Section(title: 'Батарея брелока', children: [
              Row(children: [
                const Expanded(
                  child: Text('Как быстро садится заряд: по записям самого брелока за последние ~17 часов.',
                      style: TextStyle(color: Colors.white70)),
                ),
                TextButton(
                  onPressed: state == 'on'
                      ? () => Navigator.push(context, MaterialPageRoute(builder: (_) => _BatteryPage(call: _call, name: name)))
                      : null,
                  child: const Text('Показать'),
                ),
              ]),
            ]),
          _Section(title: 'Уведомления', children: [
            SwitchListTile(
              contentPadding: EdgeInsets.zero,
              value: st['forward'] != false,
              onChanged: (v) async {
                final s = await _call('forward', {'on': v});
                if (s is Map) setState(() => st = Map<String, dynamic>.from(s));
              },
              title: const Text('Показывать на Пипе'),
              subtitle: const Text('Прочитанное на Пипе убирается и с телефона. Что видно на экране брелока, '
                  'выбирается в «Настройках брелока».', style: TextStyle(color: Colors.white54)),
            ),
            ListTile(
              contentPadding: EdgeInsets.zero,
              enabled: st['forward'] != false,
              title: const Text('Какие приложения'),
              subtitle: Text(((st['muted'] as num?)?.toInt() ?? 0) == 0 ? 'Все' : 'Выключено: ${st['muted']}',
                  style: const TextStyle(color: Colors.white54)),
              trailing: const Icon(Icons.chevron_right),
              onTap: () async {
                await Navigator.push(context, MaterialPageRoute(builder: (_) => _AppsPage(call: _call)));
                final s = await _call('status');
                if (s is Map) setState(() => st = Map<String, dynamic>.from(s));
              },
            ),
          ]),
          if (name != null)
            _Section(title: 'Настройки брелока', children: [
              Row(children: [
                const Expanded(
                  child: Text('Яркость, сон, имя, приватность уведомлений и то, что Пип замечает.',
                      style: TextStyle(color: Colors.white70)),
                ),
                TextButton(
                  onPressed: () => Navigator.push(
                      context, MaterialPageRoute(builder: (_) => _PipPage(call: _call, pip: pip, name: name))),
                  child: const Text('Открыть'),
                ),
              ]),
            ]),
          _Section(title: 'Список', children: [
            Row(children: [
              Expanded(
                child: Text(_listsLine(), style: const TextStyle(color: Colors.white70, height: 1.5)),
              ),
              TextButton(
                onPressed: () => Navigator.push(context, MaterialPageRoute(builder: (_) => _ListPage(call: _call, items: todo))),
                child: const Text('Открыть'),
              ),
            ]),
          ]),
          _Section(title: 'Погода', children: _weatherRows()),
          _Section(title: 'Ночной режим', children: _nightRows(state)),
          if (name != null) _Section(title: 'Друг далеко', children: _farRows(state)),
          if (!_pipUpdateOnTop) _Section(title: 'Обновление Пипа', children: _updateRows(state)),
          if (rel['appVersion'] != null)
            Padding(
              padding: const EdgeInsets.only(bottom: 8),
              child: Text('Версия приложения ${rel['appVersion']}', style: const TextStyle(fontSize: 12, color: Colors.white38)),
            ),
        ]),
      ),
    );
  }
}

/// What Pip notices, as the web panel lists it: the feature's number (ui/pip.h PIP_F_*), its name, what it does.
const _features = [
  (0, 'Тряска', 'встряхнёшь — закружится голова'),
  (1, 'Подуть', 'подуешь в микрофон — зажмурится'),
  (2, 'Сон экраном вниз', 'положишь экраном вниз — уснёт и погасит экран'),
  (3, 'Звук', 'Пип пищит, мурчит и ворчит'),
  (4, 'Зарядка = еда', 'на зарядке радуется и наедается'),
  (6, 'Громкие звуки', 'хлопок рядом его пугает'),
  (7, 'Друг рядом', 'замечает второго Пипа и получает от него чувства'),
];

/// Pip's own settings, kept on the keychain: the same ones the web panel has.
class _PipPage extends StatefulWidget {
  const _PipPage({required this.call, required this.pip, required this.name});
  final Future<dynamic> Function(String, [Map<String, dynamic>?]) call;
  final ValueNotifier<Map<String, dynamic>?> pip;
  final String name;

  @override
  State<_PipPage> createState() => _PipPageState();
}

class _PipPageState extends State<_PipPage> {
  double? dragged; // the brightness under the finger
  final btName = TextEditingController();
  String? named; // the name the field was last filled with

  @override
  void initState() {
    super.initState();
    widget.pip.addListener(_named);
    _named();
  }

  /// Pip's name into the field, when it is a new one: what is being typed is not written over otherwise.
  void _named() {
    final name = widget.pip.value?['btname'] as String?;
    if (name != null && name != named) btName.text = named = name;
  }

  @override
  void dispose() {
    widget.pip.removeListener(_named);
    btName.dispose();
    super.dispose();
  }

  void _set(String line) => widget.call('pipSetting', {'line': line});

  void _rename() {
    var name = btName.text.replaceAll(RegExp(r'["\\|\n\r]'), '').trim();
    if (name.isEmpty) name = 'Pip';
    while (utf8.encode(name).length > 18) {
      name = String.fromCharCodes(name.runes.take(name.runes.length - 1)); // whole letters
    }
    FocusScope.of(context).unfocus();
    btName.text = name;
    _set('btname $name');
  }

  Widget _pick(String label, int value, Map<int, String> choices, void Function(int) pick) => Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Text(label, style: const TextStyle(color: Colors.white70)),
          DropdownButton<int>(
            isExpanded: true,
            value: choices.containsKey(value) ? value : null,
            items: [for (final c in choices.entries) DropdownMenuItem(value: c.key, child: Text(c.value))],
            onChanged: (v) => v == null ? null : pick(v),
          ),
        ],
      );

  @override
  Widget build(BuildContext context) => Scaffold(
        appBar: AppBar(title: Text('Настройки ${widget.name}'), backgroundColor: _bg),
        body: ValueListenableBuilder<Map<String, dynamic>?>(
          valueListenable: widget.pip,
          builder: (_, p, __) {
            if (p == null) {
              return const Center(
                  child: Padding(padding: EdgeInsets.all(24), child: Text('Настраивается, когда брелок на связи.')));
            }
            final bright = dragged ?? (p['bright'] as num).toDouble().clamp(10, 100);
            final feat = (p['feat'] as List?) ?? const [];
            return ListView(padding: const EdgeInsets.all(18), children: [
              _Section(title: 'Экран и батарея', children: [
                Text('Яркость: ${bright.round()}%', style: const TextStyle(color: Colors.white70)),
                Slider(
                  value: bright.toDouble(),
                  min: 10,
                  max: 100,
                  divisions: 18,
                  onChanged: (v) => setState(() => dragged = v),
                  onChangeEnd: (v) async {
                    await widget.call('pipSetting', {'line': 'bright ${v.round()}'});
                    if (mounted) setState(() => dragged = null);
                  },
                ),
                _pick('Засыпать, если Пипа не трогать', (p['power'] as num).toInt(), const {
                  15: 'через 15 секунд',
                  30: 'через 30 секунд',
                  60: 'через 1 минуту',
                  120: 'через 2 минуты',
                  300: 'через 5 минут',
                  0: 'никогда (батарея сядет быстро)',
                }, (v) => _set('power $v')),
                SwitchListTile(
                  contentPadding: EdgeInsets.zero,
                  value: p['eco'] == true,
                  onChanged: (v) => _set('eco ${v ? 1 : 0}'),
                  title: const Text('Энергосбережение'),
                  subtitle: const Text('Плавности меньше, микрофон выключен, во сне выключается Bluetooth.',
                      style: TextStyle(color: Colors.white54)),
                ),
              ]),
              _Section(title: 'Уведомления', children: [
                _pick('Что видно на экране брелока', (p['privacy'] as num).toInt(), const {
                  1: 'Скрыто: текст — когда откроешь',
                  0: 'Открыто: всё сразу',
                  2: 'Выключены: не отправлять на Пипа',
                }, (v) => _set('privacy $v')),
                const Text('Коды, пароли и банки брелок не сохраняет ни в каком режиме.',
                    style: TextStyle(color: Colors.white38, fontSize: 12)),
              ]),
              _Section(title: 'Имя в Bluetooth', children: [
                Row(children: [
                  Expanded(child: TextField(controller: btName, onSubmitted: (_) => _rename())),
                  TextButton(onPressed: _rename, child: const Text('Сохранить')),
                ]),
                const Text('До 18 латинских букв или 9 русских.', style: TextStyle(color: Colors.white38, fontSize: 12)),
              ]),
              _Section(title: 'Что Пип замечает', children: [
                for (final (i, title, note) in _features)
                  if (i < feat.length)
                    SwitchListTile(
                      contentPadding: EdgeInsets.zero,
                      value: feat[i] == true,
                      onChanged: (v) => _set('feat $i ${v ? 1 : 0}'),
                      title: Text(title),
                      subtitle: Text(note, style: const TextStyle(color: Colors.white54)),
                    ),
              ]),
            ]);
          },
        ),
      );
}

/// «Спросить»: the password that lets this phone ask the AI; typed once, kept on the phone.
class _AskPassword extends StatefulWidget {
  const _AskPassword({required this.saved, required this.save});
  final bool saved;
  final Future<void> Function(String) save;

  @override
  State<_AskPassword> createState() => _AskPasswordState();
}

class _AskPasswordState extends State<_AskPassword> {
  final field = TextEditingController();

  @override
  void dispose() {
    field.dispose();
    super.dispose();
  }

  Future<void> _save() async {
    final p = field.text.trim();
    if (p.isEmpty) return;
    FocusScope.of(context).unfocus();
    await widget.save(p);
    field.clear();
  }

  @override
  Widget build(BuildContext context) => Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        const Text('Зажми палец на Пипе в «Спросить», задай простой вопрос, и он ответит. '
            'Вопрос текстом уходит в Claude (Anthropic) через сервер в Cloudflare. До 20 вопросов в день. '
            'После перезагрузки телефона открой это приложение один раз.',
            style: TextStyle(color: Colors.white70)),
        const SizedBox(height: 8),
        if (widget.saved)
          Row(children: [
            const Icon(Icons.check_circle, color: _good),
            const SizedBox(width: 12),
            const Expanded(child: Text('Пароль сохранён')),
            TextButton(onPressed: () => widget.save(''), child: const Text('Убрать')),
          ])
        else
          Row(children: [
            Expanded(
              child: TextField(
                controller: field,
                obscureText: true,
                autocorrect: false,
                enableSuggestions: false,
                onSubmitted: (_) => _save(),
                decoration: const InputDecoration(labelText: 'Пароль для ответов'),
              ),
            ),
            const SizedBox(width: 8),
            TextButton(onPressed: _save, child: const Text('Сохранить')),
          ]),
      ]);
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
      note = r == null ? 'Не получилось: проверь интернет' : (found!.isEmpty ? 'Ничего не нашлось' : '');
    });
  }

  @override
  Widget build(BuildContext context) => AlertDialog(
        backgroundColor: _panel,
        title: const Text('Город для погоды'),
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
                hintText: 'Например, Тарту',
                suffixIcon: IconButton(icon: const Icon(Icons.search), onPressed: _go),
              ),
            ),
            const SizedBox(height: 8),
            if (busy) const LinearProgressIndicator(),
            if (note.isNotEmpty) Text(note, style: const TextStyle(color: Colors.white54)),
            Flexible(
              child: ListView(shrinkWrap: true, children: [
                for (final c in found ?? const <Map<String, dynamic>>[])
                  ListTile(
                    contentPadding: EdgeInsets.zero,
                    title: Text(c['name'] as String),
                    subtitle: Text(c['region'] as String, style: const TextStyle(color: Colors.white54)),
                    onTap: () => Navigator.pop(context, c),
                  ),
              ]),
            ),
          ]),
        ),
        actions: [TextButton(onPressed: () => Navigator.pop(context), child: const Text('Отмена'))],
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
            Text(title.toUpperCase(), style: const TextStyle(color: Colors.white54, fontSize: 12, letterSpacing: 1.2)),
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
        padding: const EdgeInsets.symmetric(vertical: 6),
        child: Row(children: [
          Icon(done ? Icons.check_circle : Icons.radio_button_unchecked, color: done ? _good : Colors.white38),
          const SizedBox(width: 12),
          Expanded(
            child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
              Text(title),
              Text(note, style: const TextStyle(color: Colors.white54, fontSize: 13)),
            ]),
          ),
          if (!done) TextButton(onPressed: onTap, child: Text(action)),
        ]),
      );
}

/// The lists as the phone side gives them: [{name, items: [{id, text, done}]}].
List<Map<String, dynamic>> _lists(dynamic r) => [
      if (r is List)
        for (final l in r)
          {
            'name': (l as Map)['name'] as String,
            'items': [for (final i in l['items'] as List) Map<String, dynamic>.from(i as Map)],
          },
    ];

/// «Список»: up to three named lists; add, tick, remove. Ticks made on Pip show up here by themselves.
class _ListPage extends StatefulWidget {
  const _ListPage({required this.call, required this.items});
  final Future<dynamic> Function(String, [Map<String, dynamic>?]) call;
  final ValueNotifier<List<Map<String, dynamic>>> items;

  @override
  State<_ListPage> createState() => _ListPageState();
}

class _ListPageState extends State<_ListPage> {
  final field = TextEditingController();
  final focus = FocusNode();
  int shown = 0; // which list

  @override
  void dispose() {
    field.dispose();
    focus.dispose();
    super.dispose();
  }

  Future<void> _do(String method, [Map<String, dynamic>? args]) async {
    final r = await widget.call(method, args);
    if (r is List) widget.items.value = _lists(r);
  }

  void _add() {
    final text = field.text.trim();
    if (text.isEmpty) return;
    field.clear();
    focus.requestFocus(); // the next one right away
    _do('listAdd', {'list': shown, 'text': text});
  }

  Future<String?> _askName(String title, [String name = '']) =>
      showDialog<String>(context: context, builder: (_) => _NameDialog(title: title, name: name));

  Future<void> _new() async {
    final name = await _askName('Новый список');
    if (name == null) return;
    await _do('listNew', {'name': name});
    if (mounted) setState(() => shown = widget.items.value.length - 1);
  }

  Future<void> _rename() async {
    final name = await _askName('Название списка', widget.items.value[shown]['name'] as String);
    if (name != null) await _do('listRename', {'list': shown, 'name': name});
  }

  Future<void> _delete() async {
    final name = widget.items.value[shown]['name'];
    final yes = await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        backgroundColor: _panel,
        title: Text('Удалить «$name»?'),
        content: const Text('Список и все его строки пропадут и здесь, и на брелоке.'),
        actions: [
          TextButton(onPressed: () => Navigator.pop(ctx, false), child: const Text('Отмена')),
          FilledButton(onPressed: () => Navigator.pop(ctx, true), child: const Text('Удалить')),
        ],
      ),
    );
    if (yes != true) return;
    final index = shown;
    setState(() => shown = 0);
    await _do('listDelete', {'list': index});
  }

  @override
  Widget build(BuildContext context) => ValueListenableBuilder<List<Map<String, dynamic>>>(
        valueListenable: widget.items,
        builder: (_, lists, __) {
          if (shown >= lists.length) shown = 0;
          final items = lists.isEmpty ? const <Map<String, dynamic>>[] : lists[shown]['items'] as List<Map<String, dynamic>>;
          return Scaffold(
            appBar: AppBar(title: const Text('Списки'), backgroundColor: _bg, actions: [
              if (lists.isNotEmpty) IconButton(tooltip: 'Переименовать', icon: const Icon(Icons.edit), onPressed: _rename),
              if (lists.length > 1) IconButton(tooltip: 'Удалить список', icon: const Icon(Icons.delete_outline), onPressed: _delete),
            ]),
            body: Column(children: [
              Padding(
                padding: const EdgeInsets.symmetric(horizontal: 16),
                child: Align(
                  alignment: Alignment.centerLeft,
                  child: Wrap(spacing: 8, children: [
                    for (final (i, l) in lists.indexed)
                      ChoiceChip(label: Text(l['name'] as String), selected: i == shown, onSelected: (_) => setState(() => shown = i)),
                    if (lists.length < 3) ActionChip(avatar: const Icon(Icons.add, size: 18), label: const Text('Список'), onPressed: _new),
                  ]),
                ),
              ),
              Padding(
                padding: const EdgeInsets.symmetric(horizontal: 16),
                child: TextField(
                  controller: field,
                  focusNode: focus,
                  textInputAction: TextInputAction.done,
                  textCapitalization: TextCapitalization.sentences,
                  onSubmitted: (_) => _add(),
                  decoration: InputDecoration(
                    hintText: 'Купить, сделать…',
                    suffixIcon: IconButton(icon: const Icon(Icons.add), onPressed: _add),
                  ),
                ),
              ),
              Expanded(
                child: ListView(children: [
                  if (items.isEmpty)
                    const Padding(padding: EdgeInsets.all(18), child: Text('Пока пусто.', style: TextStyle(color: Colors.white54))),
                  for (final i in items)
                    ListTile(
                      leading: Checkbox(value: i['done'] == true, onChanged: (_) => _do('listToggle', {'id': i['id']})),
                      title: Text(i['text'] as String,
                          style: i['done'] == true
                              ? const TextStyle(color: Colors.white38, decoration: TextDecoration.lineThrough)
                              : null),
                      onTap: () => _do('listToggle', {'id': i['id']}),
                      trailing: IconButton(icon: const Icon(Icons.close, size: 20), onPressed: () => _do('listRemove', {'id': i['id']})),
                    ),
                  if (items.any((i) => i['done'] == true))
                    Padding(
                      padding: const EdgeInsets.all(8),
                      child: TextButton(onPressed: () => _do('listClear', {'list': shown}), child: const Text('Убрать отмеченные')),
                    ),
                  const Padding(
                    padding: EdgeInsets.fromLTRB(18, 8, 18, 18),
                    child: Text('На брелоке списки листаются свайпом в сторону. Всего помещается 60 строк.',
                        style: TextStyle(color: Colors.white38, fontSize: 12)),
                  ),
                ]),
              ),
            ]),
          );
        },
      );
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
        backgroundColor: _panel,
        title: Text(widget.title),
        content: TextField(
          controller: field,
          autofocus: true,
          maxLength: 19,
          textCapitalization: TextCapitalization.sentences,
          decoration: const InputDecoration(hintText: 'Покупки, дела…'),
          onSubmitted: (_) => _done(),
        ),
        actions: [
          TextButton(onPressed: () => Navigator.pop(context), child: const Text('Отмена')),
          FilledButton(onPressed: _done, child: const Text('Готово')),
        ],
      );
}

/// Whose notifications reach Pip: a switch per app, the ones that have notified on top.
/// The picker's groups, in this order (PipNotifications.category names them; the last takes the rest).
const _categories = [
  'Общение', 'Соцсети', 'Деньги', 'Покупки и доставка', 'Музыка и видео', 'Карты и поездки', 'Работа и учёба', 'Игры', 'Другое'
];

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
            : const Icon(Icons.apps, size: 40, color: Colors.white38),
        title: Text(a['name'] as String),
        subtitle: a['seen'] == true
            ? const Text('присылало уведомления', style: TextStyle(color: Colors.white38, fontSize: 12))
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
          child: Text(t.toUpperCase(), style: const TextStyle(color: Colors.white54, fontSize: 12, letterSpacing: 1.2)),
        );
    return Scaffold(
      appBar: AppBar(title: const Text('Какие приложения'), backgroundColor: _bg),
      body: all == null
          ? const Center(child: CircularProgressIndicator())
          : Column(children: [
              Padding(
                padding: const EdgeInsets.symmetric(horizontal: 16),
                child: TextField(
                  decoration: const InputDecoration(hintText: 'Поиск', prefixIcon: Icon(Icons.search)),
                  onChanged: (v) => setState(() => filter = v),
                ),
              ),
              Expanded(
                child: ListView(children: [
                  for (final g in groups.entries)
                    if (g.value.isNotEmpty) ...[head('${g.key} · ${g.value.length}'), ...g.value.map(_row)],
                  if (shown.isEmpty) const Padding(padding: EdgeInsets.all(16), child: Text('Ничего не нашлось')),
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

String _duration(int minutes) => minutes >= 60 ? '${minutes ~/ 60} ч ${minutes % 60} мин' : '$minutes мин';

/// The keychain's battery log: a chart of the charge and, for each start, how fast it ran down.
class _BatteryPage extends StatefulWidget {
  const _BatteryPage({required this.call, required this.name});
  final Future<dynamic> Function(String, [Map<String, dynamic>?]) call;
  final String name;

  @override
  State<_BatteryPage> createState() => _BatteryPageState();
}

class _BatteryPageState extends State<_BatteryPage> {
  List<List<int>>? rows;
  bool failed = false;

  @override
  void initState() {
    super.initState();
    _load();
  }

  Future<void> _load() async {
    setState(() => {rows = null, failed = false});
    final r = await widget.call('batteryLog');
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
  Widget build(BuildContext context) {
    final all = rows;
    final starts = all == null ? <_Start>[] : _starts(all);
    return Scaffold(
      appBar: AppBar(title: Text('Батарея ${widget.name}'), backgroundColor: _bg, actions: [
        IconButton(tooltip: 'Обновить', icon: const Icon(Icons.refresh), onPressed: all == null && !failed ? null : _load),
      ]),
      body: failed
          ? const Center(child: Text('Не получилось прочитать: брелок на связи?'))
          : all == null
              ? const Center(
                  child: Column(mainAxisSize: MainAxisSize.min, children: [
                  CircularProgressIndicator(),
                  SizedBox(height: 12),
                  Text('Читаю записи с брелока…', style: TextStyle(color: Colors.white54)),
                ]))
              : all.isEmpty
                  ? const Center(child: Text('Записей пока нет: брелок пишет по одной в минуту.'))
                  : ListView(padding: const EdgeInsets.all(18), children: [
                      SizedBox(height: 180, child: CustomPaint(painter: _ChargePainter(all), size: Size.infinite)),
                      Padding(
                        padding: const EdgeInsets.only(top: 6, bottom: 12),
                        child: Text('Заряд за последние ${_duration(min(all.length, 24 * 60))} работы. Зелёное: на зарядке; '
                            'черта: брелок включился заново (перезапуск или обновление).',
                            style: const TextStyle(color: Colors.white38, fontSize: 12)),
                      ),
                      // the latest, and the others long enough off the cable to say something (restarts leave short ones)
                      for (final (i, s) in starts.indexed.toList().reversed)
                        if (i == starts.length - 1 || s.onBattery >= 15) _startCard(s, i == starts.length - 1, starts.length - i),
                    ]),
    );
  }

  Widget _startCard(_Start s, bool latest, int back) {
    final rate = s.rate;
    final litPct = s.onBattery == 0 ? 0 : s.lit ~/ s.onBattery;
    final eco = s.onBattery == 0 ? 0 : s.eco * 100 ~/ s.onBattery;
    return _Section(title: latest ? 'С последнего включения' : 'Включение ${back - 1} назад', children: [
      if (s.onBattery == 0)
        const Text('Всё время на зарядке.', style: TextStyle(color: Colors.white70))
      else ...[
        Text(rate == null
            ? '${_duration(s.onBattery)} без зарядки: мало, чтобы судить'
            : '≈ ${rate.toStringAsFixed(1)} % в час: полного заряда хватит на ≈ ${(100 / rate).toStringAsFixed(0)} ч',
            style: TextStyle(fontSize: 16, color: rate == null ? Colors.white70 : Colors.white)),
        const SizedBox(height: 4),
        Text('${_duration(s.onBattery)} без зарядки, ${s.from} → ${s.to} %. Экран горел $litPct % времени; '
            'энергосбережение ${eco >= 50 ? 'вкл' : 'выкл'}.', style: const TextStyle(color: Colors.white54, fontSize: 13)),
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
    final grid = Paint()..color = Colors.white12;
    for (final p in [0, 50, 100]) {
      final y = size.height * (1 - p / 100);
      canvas.drawLine(Offset(0, y), Offset(size.width, y), grid);
      final tp = TextPainter(text: TextSpan(text: '$p %', style: const TextStyle(color: Colors.white38, fontSize: 10)),
          textDirection: TextDirection.ltr)..layout();
      tp.paint(canvas, Offset(0, (y - tp.height - 1).clamp(0, size.height - tp.height)));
    }
    if (shown.length < 2) return;
    final dx = size.width / (shown.length - 1);
    Offset at(int i) => Offset(i * dx, size.height * (1 - shown[i][3] / 100));
    for (var i = 1; i < shown.length; i++) {
      final a = shown[i - 1], b = shown[i];
      if (b[0] != a[0] + 1 || b[1] < a[1]) { // a new start
        canvas.drawLine(Offset(i * dx, 0), Offset(i * dx, size.height), Paint()..color = Colors.white30..strokeWidth = 1);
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
            const Text('Что нового:', style: TextStyle(color: Colors.white54, fontSize: 13)),
            for (final line in lines)
              Padding(
                padding: const EdgeInsets.only(top: 4),
                child: Row(crossAxisAlignment: CrossAxisAlignment.start, children: [
                  const Text('•  ', style: TextStyle(color: _accent)),
                  Expanded(child: Text(line, style: const TextStyle(color: Colors.white70, fontSize: 14))),
                ]),
              ),
          ]),
        );
}

/// Pip's battery: a cell filled by the charge, green while charging, red when low.
class _Battery extends StatelessWidget {
  const _Battery({required this.percent, required this.charging});
  final int percent;
  final bool charging;

  @override
  Widget build(BuildContext context) {
    final color = charging ? _good : (percent <= 20 ? const Color(0xFFFF453A) : Colors.white);
    return Row(mainAxisSize: MainAxisSize.min, children: [
      Container(
        width: 28,
        height: 14,
        padding: const EdgeInsets.all(2),
        decoration: BoxDecoration(border: Border.all(color: Colors.white54, width: 1.4), borderRadius: BorderRadius.circular(4)),
        child: FractionallySizedBox(
          alignment: Alignment.centerLeft,
          widthFactor: (percent / 100).clamp(0.04, 1.0),
          child: DecoratedBox(decoration: BoxDecoration(color: color, borderRadius: BorderRadius.circular(1.5))),
        ),
      ),
      Container(width: 2.5, height: 6, color: Colors.white54),
      const SizedBox(width: 7),
      Text('$percent%', style: const TextStyle(color: Colors.white70, fontSize: 13, fontFeatures: [FontFeature.tabularFigures()])),
      if (charging) const Icon(Icons.bolt, size: 16, color: _good),
    ]);
  }
}

/// Pip's eyes as on the keychain: white ovals with dark pupils on a round black face, scooped from below when glad.
/// Linked, they glance about as on a turning head and blink; not linked, they sleep.
class _Eyes extends StatefulWidget {
  const _Eyes({required this.on});
  final bool on;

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
  Widget build(BuildContext context) => SizedBox(width: 88, height: 88, child: CustomPaint(painter: _EyesPainter(this)));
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
