# `!tg!` Library — Telegram Bot API Integration (v5.0)

- `telegram_init(token)` / `tg_init(token)` — Initializes a Telegram Bot API session with the given bot token.
- `tg_poll([offset])` — Polls incoming updates and messages from the Telegram Bot API.
- `tg_get_user()` / `tg_get_chat_id()` / `tg_get_msg_id()` / `tg_get_callback()` — Accessors for the current update's sender, chat ID, message ID, and callback data.
- `send_message(chat_id, text)` / `tg_send(chat_id, text)` / `tg_reply(text)` — Sends a text message to a chat.
- `tg_send_btn(chat_id, text, buttons)` / `tg_send_inline(...)` / `tg_send_webapp(...)` — Sends messages with reply/inline keyboards or WebApp buttons.
- `send_photo(chat_id, photo_path)` / `tg_send_photo(chat_id, photo_path)` — Sends an image file to a chat.
- `send_document(chat_id, document_path)` — Sends a document or arbitrary file to a chat.
- `tg_edit(chat_id, msg_id, text)` / `tg_del(chat_id, msg_id)` — Edits or deletes an existing message.
