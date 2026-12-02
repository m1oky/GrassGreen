# Библиотека `!tg!` — Интеграция с Telegram Bot API (v5.0)

- `telegram_init(token)` / `tg_init(token)` — Инициализация сессии бота с указанным токеном доступа Bot API.
- `tg_poll([offset])` — Получение новых входящих сообщений и событий от Telegram API.
- `tg_get_user()` / `tg_get_chat_id()` / `tg_get_msg_id()` / `tg_get_callback()` — Извлечение данных текущего события.
- `send_message(chat_id, text)` / `tg_send(chat_id, text)` / `tg_reply(text)` — Отправка текстового сообщения в чат по его идентификатору.
- `tg_send_btn(chat_id, text, buttons)` / `tg_send_inline(...)` / `tg_send_webapp(...)` — Отправка сообщений с клавиатурами и WebApp-кнопками.
- `send_photo(chat_id, photo_path)` / `tg_send_photo(chat_id, photo_path)` — Отправка файла изображения в указанный чат.
- `send_document(chat_id, document_path)` — Отправка документа или произвольного файла в чат.
- `tg_edit(chat_id, msg_id, text)` / `tg_del(chat_id, msg_id)` — Редактирование и удаление сообщений.
