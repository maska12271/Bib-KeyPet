// The app's language, chosen once at the first start and in the settings after; Bib is told the same ("lang xx").
// Every text on the screen is written where it is used, in all three: tr(English, Estonian, Russian).
import 'package:flutter/foundation.dart';

const languages = {'en': 'English', 'et': 'Eesti', 'ru': 'Русский'};

final appLang = ValueNotifier<String>('en');

String tr(String en, String et, String ru) => switch (appLang.value) { 'et' => et, 'ru' => ru, _ => en };
