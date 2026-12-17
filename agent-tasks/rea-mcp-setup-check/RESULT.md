# Проверка MCP REA — 17 октября 2026

REA 6.5.0 зарегистрирован в `~/.codex/config.toml`.
Резервная копия: `~/.codex/config.toml.rea.backup`.
Все остальные настройки семантически совпадают с резервной копией.
Комплектный скилл установлен в `~/.agents/skills/reverse-engineer-anything`.
Для длительных вызовов Ghidra задан `tool_timeout_sec = 300`.

Реальная проверка выполнена по MCP stdio с командой и env из конфигурации:

- initialize: `rea@6.5.0`, protocol `2025-11-25`;
- tools/list: 207 инструментов;
- binary_session: ответ успешен, Ghidra доступна;
- open_binary: исходный локальный `.text` открыт как raw ARM с базой 0x2000;
- analyze_function: Ghidra 12.1.2 успешно проанализировала 0x163f10;
- close_binary: сессия анализа успешно закрыта.

Evidence: `ev_3ed23d510574f1ca054098a887a9ffaab4c118c4420b635436a63edcb27b2cac`.
Полный результат — `03-analyze_function.json`, сводка — `verification.json`.
Это проверка MCP-сервера отдельным SDK-клиентом, а не доказательство подключения
REA к уже работающему чату Codex. В каталоге инструментов текущего чата REA ещё
отсутствует; требуется перезапуск/переподключение Codex.

Камера не подключалась, код прошивки не выполнялся, файл прошивки не изменён.

## Последующая проверка в текущем чате

На этапе task runtime вызов `mcp__rea__binary_session` выполнен непосредственно инструментом этого чата. REA6.5.0 ответил, expected package version совпала (`alignment=aligned`), Ghidra12.1.2/Java21 доступны, target закрыт. Предыдущее замечание об отсутствии REA в каталоге относится к первоначальному setup check. Текущий ответ: [rea-current-chat-task-milestone.json](../../open-firmware/evidence/rea-current-chat-task-milestone.json). Проверка readiness не подтверждает все207 операций или аппаратную эквивалентность анализа.
