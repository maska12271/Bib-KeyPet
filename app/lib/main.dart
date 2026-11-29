// Pip's app: the link to the keychain. The link itself is native (Android: PipLink, PipService, PipNotifications)
// so it keeps going with the screen closed; this screen picks the keychain, asks for the permissions and shows how
// it is going. Channels: "pip/link" (methods), "pip/events" (status, keychains found, Pip's lines).
import 'dart:async';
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
      if (s is Map) setState(() => st = Map<String, dynamic>.from(s));
    });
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
        setState(() => st = m);
        _offerLater();
      case 'update':
        setState(() => up = m);
        _offerLater();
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
    return [
      Text('Сейчас на брелоке: ${up['pip'] ?? '—'}', style: const TextStyle(color: Colors.white70)),
      if (newest != null)
        Text(onPip != null && !offer ? 'Это последняя версия' : 'Последняя версия: $newest',
            style: TextStyle(color: offer ? _accent : Colors.white54)),
      if (offer) _Notes(_newerNotes(rel['firmwareNotes'], onPip)),
      if (loading) const Padding(padding: EdgeInsets.only(top: 8), child: Text('Скачиваю прошивку…')),
      if (error.isNotEmpty) Text(error, style: const TextStyle(color: _accent)),
      if (offer && !busy && !loading)
        Padding(
          padding: const EdgeInsets.only(top: 8),
          child: FilledButton(
              onPressed: state == 'on' ? () => _call('updatePip') : null, child: Text('Обновить Пипа до $newest')),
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
          FilledButton(onPressed: state == 'on' ? () => _call('startUpdate') : null, child: const Text('Обновить')),
      ]),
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

  /// A new version of the app, or of Pip's firmware: a window as soon as it is known, once; "Позже" skips it.
  Future<void> _offer() async {
    if (asking || !mounted) return;
    final app = rel['appNew'] as String?;
    if (app != null && offeredApp != app && rel['appStage'] == 'none') {
      offeredApp = app;
      final go = await _ask('Новая версия приложения $app', _newerNotes(rel['appNotes'], rel['appVersion'] as String?));
      if (go) {
        _call('updateApp'); // the app restarts: nothing else to offer now
      } else {
        _offerLater();
      }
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
          child: FilledButton(onPressed: () => _call('updateApp'), child: const Text('Обновить приложение')),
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

  String _weatherLine() {
    final err = st['weatherError'] as String?;
    if (err != null) return err;
    final at = (st['weatherAt'] as num?)?.toInt() ?? 0;
    if (at == 0) return st['city'] == null ? 'Выбери город, и Пип покажет погоду' : 'Загружается…';
    final t = DateTime.fromMillisecondsSinceEpoch(at);
    String two(int v) => v.toString().padLeft(2, '0');
    return '${st['weather'] ?? ''}  ·  ${two(t.hour)}:${two(t.minute)}';
  }

  Future<void> _pickCity() async {
    final city = await showDialog<Map<String, dynamic>>(context: context, builder: (_) => _CityDialog(search: (q) => _call('citySearch', {'query': q})));
    if (city == null) return;
    final s = await _call('setCity', {'name': city['name'], 'lat': city['lat'], 'lon': city['lon']});
    if (s is Map) setState(() => st = Map<String, dynamic>.from(s));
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
              const Text('Пип называется так, как его назвали в панели (Boba, Biba…) или «Pip».',
                  style: TextStyle(color: Colors.white60)),
              const SizedBox(height: 12),
              if (list.isEmpty && !scanning) const Text('Никого не нашлось. Брелок рядом и не спит?'),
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
                        if (s is Map) setState(() => st = Map<String, dynamic>.from(s));
                      },
                    ),
                ]),
              ),
            ]),
          ),
        );
      }),
    );
    sheetSet = null;
    _call('stopScan');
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
                    : 'Забудь брелок в настройках Bluetooth телефона, а на брелоке в приложении Bluetooth нажми «забыть '
                        'всё», потом выбери его здесь снова.'),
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
              done: st['battery'] == true,
              title: 'Работа в фоне',
              note: 'Чтобы Android не отключал связь, когда приложение закрыто',
              action: 'Разрешить',
              onTap: () => _call('battery'),
            ),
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
                  'решает его настройка приватности.', style: TextStyle(color: Colors.white54)),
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
          _Section(title: 'Погода', children: [
            Row(children: [
              Expanded(
                child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                  Text(st['city'] as String? ?? 'Город не выбран', style: const TextStyle(fontSize: 16)),
                  const SizedBox(height: 2),
                  Text(_weatherLine(), style: const TextStyle(color: Colors.white54, fontSize: 13)),
                ]),
              ),
              TextButton(onPressed: _pickCity, child: const Text('Город')),
              if (st['city'] != null)
                IconButton(
                  tooltip: 'Обновить',
                  icon: const Icon(Icons.refresh),
                  onPressed: () async {
                    final s = await _call('weatherRefresh');
                    if (s is Map) setState(() => st = Map<String, dynamic>.from(s));
                  },
                ),
            ]),
            const Text('Прогноз: Open-Meteo.com (CC BY 4.0). Отправляются только координаты выбранного города.',
                style: TextStyle(color: Colors.white30, fontSize: 11)),
          ]),
          _Section(title: 'Ночной режим', children: _nightRows(state)),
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

/// Whose notifications reach Pip: a switch per app, the ones that have notified on top.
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
        title: Text(a['name'] as String),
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
    final seen = shown.where((a) => a['seen'] == true).toList();
    final rest = shown.where((a) => a['seen'] != true).toList();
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
                  if (seen.isNotEmpty) head('Присылали уведомления'),
                  ...seen.map(_row),
                  if (rest.isNotEmpty) head('Остальные'),
                  ...rest.map(_row),
                  if (shown.isEmpty) const Padding(padding: EdgeInsets.all(16), child: Text('Ничего не нашлось')),
                ]),
              ),
            ]),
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
