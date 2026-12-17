# Индекс доказательств аудита 16 октября 2026

Начать с [итогового отчёта](AUDIT_REPORT_RU.md). Все команды ниже выполняются из корня проекта. Они работают с локальными файлами и сохраняют новые результаты в эту папку. Камера и SD не используются. Нужны существующие Python/Capstone, Node, ARM assembler/objcopy; ExifTool и ffprobe для медиа.

| Вопрос | Подробный отчёт | Первичные результаты | Повторение |
|---|---|---|---|
| Контейнер, SUM, границы, decoder models | [REPACK_BOOT_AUDIT](REPACK_BOOT_AUDIT.md) | `repack_verify.json`, `repack_zip_identity.json`, `repack_sources_sha256.json`, `repack_ipl_decode_chain.txt` | `python3 agent-tasks/audit-2026-10-16/repack_verify.py` |
| Повторная сборка контейнера | тот же | `repack_reproduced_firmware.bin`, `repack_reproduce.log` | `node agent-tasks/audit-2026-10-16/repack_reproduce.js` |
| Отдельный codec overlap regression | тот же | `repack_overlap_probe.json`, `.log`, `repack_overlap_probe_input.bin`, `repack_overlap_probe_compressed.bin` | `python3 agent-tasks/audit-2026-10-16/repack_overlap_check.py` |
| Payload format, ABI, patch sites, bypasses | [PATCH_PAYLOAD_AUDIT](PATCH_PAYLOAD_AUDIT.md) | `patch_checks.json`, `patch_disasm.txt`, повторные payload binaries | `python3 agent-tasks/audit-2026-10-16/patch_checks.py`; `python3 agent-tasks/audit-2026-10-16/patch_disasm.py > agent-tasks/audit-2026-10-16/patch_disasm.txt` |
| Сенсор, DNG, lens, CPU, temperature | [RESEARCH_CLAIMS_AUDIT](RESEARCH_CLAIMS_AUDIT.md) | `claims_data.json`, `claims_disassembly.txt`, `claims_exiftool.txt`, `claims_ffprobe.json` | `python3 agent-tasks/audit-2026-10-16/claims_reproduce.py` |
| GATT, HTTP table, literals, RTOS ABI | [NETWORK_SDK_AUDIT](NETWORK_SDK_AUDIT.md) | `root_disassembly.txt` | `python3 agent-tasks/audit-2026-10-16/root_probe.py > agent-tasks/audit-2026-10-16/root_disassembly.txt` |
| Буквальный Python SDK из отчёта | тот же | `root_client_checks.json` | `python3 agent-tasks/audit-2026-10-16/root_client_checks.py > agent-tasks/audit-2026-10-16/root_client_checks.json` |
| Исторические FHD24/30 клипы | итоговый отчёт | `root_media.json` | `python3 agent-tasks/audit-2026-10-16/root_media_checks.py` |
| Старые верификаторы | NETWORK_SDK_AUDIT | `root_existing_verify_sections.txt`, `root_existing_positive_control.txt` | task12 `verify_sections.py` (ожидается struct.error) и `positive_control_verification.py` |
| Реальный REA/Ghidra dossier | NETWORK_SDK_AUDIT | `rea_auth_function_retry.json`, `rea_text_snapshot.json` | команда ниже |

Использованная команда REA (CLI расположен в отдельном временном npm-cache; после очистки cache путь потребуется восстановить):

```sh
GHIDRA_INSTALL_DIR=/opt/homebrew/Cellar/ghidra/12.1.2/libexec \
JAVA_HOME=/opt/homebrew/opt/openjdk@21/libexec/openjdk.jdk/Contents/Home \
REA_GHIDRA_STARTUP_TIMEOUT_MS=240000 \
/private/tmp/yi-m1-rea-npm-cache/_npx/ad9a3fdbcad992c6/node_modules/.bin/rea function \
'research/YI-M1-firmware-3.2-int/3.2-int/firmware.bin.0.00008192.decompressed' \
0x163f10 --target-format raw-binary --architecture arm --entry-point 0x2000 \
--provider ghidra --snapshot agent-tasks/audit-2026-10-16/rea_text_snapshot.json --format json
```

Для запуска может требоваться разрешение среды на compiler cache и локальные helper-процессы. Успешный dossier — конкретное статическое наблюдение предоставленного файла. Он не удостоверяет его соответствие памяти камеры. Идентификатор Evidence не является отметкой проверки всей прошивки.

`repack_*_sequential.decompressed` — альтернативная модель. `repack_*_project.decompressed` — независимая реализация существующей JS-модели. Ни одно название файла не означает, что камера исполнила или отдала эти байты. Сгенерированный `repack_reproduced_firmware.bin` является **аудиторской копией**, а не разрешением/рекомендацией её прошивать.

Списки исходных SHA сохранены в [INPUT_MANIFEST.json](INPUT_MANIFEST.json); контроль целостности результатов — [OUTPUT_MANIFEST.json](OUTPUT_MANIFEST.json). Поля paths относительны к workspace. SHA подтверждает идентичность локальных байтов; подлинность производителя и аппаратную совместимость сам по себе не устанавливает.
