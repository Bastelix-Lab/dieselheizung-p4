#!/usr/bin/env python3
"""Compile the real pinned SDK function before/after our build-only fix.

Usage: python3 tests/test_sdk_http_redirect.py /path/to/ESP8266_RTOS_SDK
No network or target hardware is used; the SDK checkout remains untouched.
"""
import importlib.util
import hashlib
from pathlib import Path
import re
import subprocess
import sys
import tempfile

base = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("http_patch", base / "firmware/compat/patch_http_redirect.py")
patch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(patch)
sdk_file = (Path(sys.argv[1]) / "components/esp_http_client/esp_http_client.c") if len(sys.argv) > 1 else None
if sdk_file:
    original = sdk_file.read_bytes()
    adapted = patch.adapt(original)
else:
    # Run the exact pinned function excerpt even on a host without the SDK.
    # A real-SDK invocation additionally checks the full 54-KB source checksum.
    fixture = (base / "tests/fixtures/sdk_v34_http_response.c").read_text()
    original = re.search(r"static esp_err_t esp_http_check_response\([^\n]+\)\n\{.*?\n\}\n", fixture, re.S)[0].encode()
    assert hashlib.sha256(original).hexdigest() == "6066f66aa11462ce3a0956392521346d8cee989fab71f6c0034c3a51e8be0e2c"
    adapted = patch._adapt_text(original.decode()).encode()
try:
    patch.adapt(original + b"\n")
except ValueError:
    pass
else:
    raise AssertionError("Unknown SDK source was accepted")

preamble = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_HTTP_MAX_REDIRECT -3
#define ESP_LOGE(...) ((void)0)
enum {HttpStatus_MovedPermanently=301, HttpStatus_Found=302,
      HttpStatus_TemporaryRedirect=307, HttpStatus_Unauthorized=401};
struct response {int status_code;};
struct client {int redirect_counter,max_redirection_count,process_again;
               bool disable_auto_redirect; struct response *response;};
typedef struct client *esp_http_client_handle_t;
static unsigned redirects, auths;
static void esp_http_client_set_redirection(esp_http_client_handle_t client) {(void)client;redirects++;}
static void esp_http_client_add_auth(esp_http_client_handle_t client) {(void)client;auths++;}
'''
tests = r'''
int main(void) {
 struct response response={200};
 struct client client={.max_redirection_count=10,.disable_auto_redirect=true,.response=&response};
#if PATCHED
 assert(esp_http_check_response(&client)==ESP_OK); // Real hardware regression.
 assert(!redirects && !auths && !client.redirect_counter && !client.process_again);
 int redirect_statuses[]={301,302,307};
 for(unsigned i=0;i<sizeof(redirect_statuses)/sizeof(*redirect_statuses);i++) {
  response.status_code=redirect_statuses[i];
  assert(esp_http_check_response(&client)==ESP_ERR_HTTP_MAX_REDIRECT);
  assert(!redirects && !client.redirect_counter && !client.process_again);
 }
 // Other statuses are delivered to production transport's strict status==200
 // check, never followed. In particular a 308 unsupported by this SDK is not
 // accidentally followed either.
 int other_statuses[]={200,204,303,308,400,403,404,500,503};
 for(unsigned i=0;i<sizeof(other_statuses)/sizeof(*other_statuses);i++) {
  response.status_code=other_statuses[i];
  assert(esp_http_check_response(&client)==ESP_OK && !redirects);
 }
 // Preserve the SDK's generic opt-in redirect functionality for other users.
 client.disable_auto_redirect=false;response.status_code=302;
 assert(esp_http_check_response(&client)==ESP_OK && redirects==1);
 assert(client.redirect_counter==1 && client.process_again==1);
 client.redirect_counter=10;
 assert(esp_http_check_response(&client)==ESP_ERR_HTTP_MAX_REDIRECT && redirects==1);
 response.status_code=200;
 assert(esp_http_check_response(&client)==ESP_OK && redirects==1);
 response.status_code=401;
 assert(esp_http_check_response(&client)==ESP_OK && auths==1);
 puts("OK: actual patched SDK accepts 200, refuses redirects without following, preserves limit/auth behavior");
#else
 assert(esp_http_check_response(&client)==ESP_ERR_HTTP_MAX_REDIRECT);
 assert(!redirects && !auths);
 puts("OK: actual unpatched SDK reproduces failure for 200 with disable_auto_redirect");
#endif
 return 0;
}
'''
with tempfile.TemporaryDirectory() as directory:
    directory = Path(directory)
    for changed, source in ((0, original), (1, adapted)):
        function = re.search(r"static esp_err_t esp_http_check_response\([^\n]+\)\n\{.*?\n\}\n", source.decode(), re.S)
        assert function, "SDK response function not found"
        path = directory / ("patched.c" if changed else "original.c")
        path.write_text(preamble + function[0] + tests)
        binary = path.with_suffix("")
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                        f"-DPATCHED={changed}", str(path), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
if sdk_file:
    assert sdk_file.read_bytes() == original
print("OK: pinned source validation, unknown-source rejection, no SDK checkout modifications")
