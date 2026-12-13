import 'package:flutter/material.dart';

import 'pages/home_page.dart';
import 'theme/app_theme.dart';

void main() {
  runApp(const KamiPrintApp());
}

class KamiPrintApp extends StatelessWidget {
  const KamiPrintApp({super.key});

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      title: 'mikuprint',
      debugShowCheckedModeBanner: false,
      theme: buildKamiTheme(),
      home: const HomePage(),
    );
  }
}
