// Pip's app: the link to the keychain. The link itself is native (Android: PipLink, PipService, PipNotifications)
// so it keeps going with the screen closed; this screen picks the keychain, asks for the permissions and shows how
// it is going. Channels: "pip/link" (methods), "pip/events" (status, keychains found, Pip's lines).
import 'dart:async';

import 'package:flutter/material.dart';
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
  final lines = <String>[]; // the last lines from Pip, for the curious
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
      case 'update':
        setState(() => up = m);
      case 'releases':
        setState(() => rel = m);
      case 'found':
        found[m['address'] as String] = m;
        sheetSet?.call(() {});
      case 'scanDone':
        scanning = false;
        sheetSet?.call(() {});
      case 'line':
        setState(() {
          lines.add(m['line'] as String);
          if (lines.length > 6) lines.removeAt(0);
        });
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
                const SizedBox(width: 16),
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
                  ]),
                ),
                FilledButton.tonal(onPressed: _pick, child: Text(name == null ? 'Найти' : 'Сменить')),
              ]),
            ),
          ),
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
          _Section(title: 'Обновление Пипа', children: _updateRows(state)),
          _Section(title: 'Время', children: [
            Row(children: [
              const Expanded(
                child: Text('Ставится само при каждом подключении.', style: TextStyle(color: Colors.white70)),
              ),
              TextButton(onPressed: state == 'on' ? () => _call('syncTime') : null, child: const Text('Сейчас')),
            ]),
          ]),
          if (rel['appVersion'] != null)
            Padding(
              padding: const EdgeInsets.only(bottom: 8),
              child: Text('Версия приложения ${rel['appVersion']}', style: const TextStyle(fontSize: 12, color: Colors.white38)),
            ),
          if (lines.isNotEmpty)
            Padding(
              padding: const EdgeInsets.only(top: 4),
              child: Text(lines.join('\n'),
                  style: const TextStyle(fontFamily: 'monospace', fontSize: 11, color: Colors.white30)),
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

/// Pip's two eyes: open and white when linked, half shut when not.
class _Eyes extends StatelessWidget {
  const _Eyes({required this.on});
  final bool on;

  @override
  Widget build(BuildContext context) => Container(
        width: 64,
        height: 64,
        decoration: const BoxDecoration(color: Colors.black, shape: BoxShape.circle),
        child: Row(mainAxisAlignment: MainAxisAlignment.center, children: [
          for (var i = 0; i < 2; i++)
            AnimatedContainer(
              duration: const Duration(milliseconds: 300),
              margin: const EdgeInsets.symmetric(horizontal: 4),
              width: 12,
              height: on ? 20 : 5,
              decoration: BoxDecoration(color: on ? Colors.white : Colors.white54, borderRadius: BorderRadius.circular(5)),
            ),
        ]),
      );
}
