import 'package:flutter/material.dart';
import 'package:path_provider/path_provider.dart';

import 'pages/home_page.dart';
import 'services/mikuprint_ffi.dart';
import 'theme/app_theme.dart';

Future<void> main() async {
  WidgetsFlutterBinding.ensureInitialized();
  try {
    final dir = await getTemporaryDirectory();
    await dir.create(recursive: true);
    MikuPrintCore.setTempDir(dir.path);
  } catch (_) {}
  runApp(const KamiPrintApp());
}

class KamiPrintApp extends StatelessWidget {
  const KamiPrintApp({super.key});

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      title: 'mikuprint',
      debugShowCheckedModeBanner: false,
      theme: buildMikuTheme(),
      home: const HomePage(),
    );
  }
}
