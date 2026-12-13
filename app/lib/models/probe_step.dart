enum StepStatus { pending, running, done, failed }

/// 配置打印机时逐条展示的步骤。
class ProbeStep {
  final String title;
  final StepStatus status;
  final String? note;

  const ProbeStep(this.title, {this.status = StepStatus.pending, this.note});

  ProbeStep copyWith({StepStatus? status, String? note}) => ProbeStep(
        title,
        status: status ?? this.status,
        note: note ?? this.note,
      );
}
