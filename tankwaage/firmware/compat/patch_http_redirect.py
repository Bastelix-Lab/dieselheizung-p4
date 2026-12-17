#!/usr/bin/env python3
"""Build-only fix for ESP8266_RTOS_SDK v3.4's unconditional redirect guard.

Keep the upstream Apache-2.0 notices. Unknown SDK source versions fail closed;
the SDK checkout itself is never modified.
"""
import hashlib
from pathlib import Path
import sys

UPSTREAM_SHA256 = "a185d5ae6e147e0d751ef092faae07cff69efcd9a161d2b56800e98f1f278e6e"
GUARD = '''    if (client->redirect_counter >= client->max_redirection_count || client->disable_auto_redirect) {
        ESP_LOGE(TAG, "Error, reach max_redirection_count count=%d", client->redirect_counter);
        return ESP_ERR_HTTP_MAX_REDIRECT;
    }
'''
ANCHOR = '''        case HttpStatus_TemporaryRedirect:
            esp_http_client_set_redirection(client);'''


def adapt(data):
    if hashlib.sha256(data).hexdigest() != UPSTREAM_SHA256:
        raise ValueError("Unknown ESP8266 SDK HTTP client source; review redirect fix")
    return _adapt_text(data.decode("utf-8")).encode("utf-8")


def _adapt_text(text):
    if text.count(GUARD) != 1 or text.count(ANCHOR) != 1:
        raise ValueError("SDK redirect patch anchors are not unique")
    text = text.replace(GUARD, "", 1)
    inside = "".join("        " + line if line.strip() else line
                     for line in GUARD.splitlines(keepends=True))
    text = text.replace(ANCHOR, '''        case HttpStatus_TemporaryRedirect:
            /* Bastelix-Lab: refuse redirects without rejecting normal 200 replies. */
''' + inside + "            esp_http_client_set_redirection(client);", 1)
    return text


def main():
    if len(sys.argv) != 3:
        raise SystemExit("usage: patch_http_redirect.py SDK_SOURCE BUILD_SOURCE")
    source, destination = map(Path, sys.argv[1:])
    if source.resolve() == destination.resolve():
        raise SystemExit("Refusing to modify SDK checkout")
    data = adapt(source.read_bytes())
    destination.parent.mkdir(parents=True, exist_ok=True)
    if not destination.exists() or destination.read_bytes() != data:
        destination.write_bytes(data)


if __name__ == "__main__":
    main()
