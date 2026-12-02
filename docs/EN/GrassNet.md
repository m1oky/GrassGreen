# `!GrassNet!` Library — Networking & Socket Servers (v5.0)

- `connect(ip, [port])` — Connects to a target IP address or hostname.
- `send(url, [method], [body])` — Sends an HTTP or HTTPS request.
- `agent { browser "..."; device "..."; }` / `net_set_agent(browser, device)` — Configures the HTTP User-Agent profile.
- `accept()` — Accepts an incoming client connection on a socket server.
- `create_serv() { port: 443; IP: 127.0.0.1; password: 1234; certainIP: 127.0.0.1; }` — Configures and launches a TCP/IP server.
- `async` — Runs networking operations asynchronously.
- `API("token_or_key")` — Sets the authorization API token/key for outgoing requests.
- `ping(host)` — Measures round-trip ICMP/network latency (ms) to `host`.
- `resolve_ip(domain)` — Resolves a domain name to an IPv4 address via DNS.
- `local_ip()` — Returns the machine's local IPv4 address.
- `download(url, path)` — Downloads a file from a URL to local disk.
- `net_status()` — Returns the HTTP status code of the last request (e.g. `200` or `404`).
- `net_close()` — Closes active network sockets and stops the server.
