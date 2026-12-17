// Copyright 2015-2018 Espressif Systems (Shanghai) PTE LTD
// SPDX-License-Identifier: Apache-2.0
// Exact function excerpt: ESP8266_RTOS_SDK v3.4/components/esp_http_client/esp_http_client.c
// Whole upstream source SHA256: a185d5ae6e147e0d751ef092faae07cff69efcd9a161d2b56800e98f1f278e6e

static esp_err_t esp_http_check_response(esp_http_client_handle_t client)
{
    if (client->redirect_counter >= client->max_redirection_count || client->disable_auto_redirect) {
        ESP_LOGE(TAG, "Error, reach max_redirection_count count=%d", client->redirect_counter);
        return ESP_ERR_HTTP_MAX_REDIRECT;
    }
    switch (client->response->status_code) {
        case HttpStatus_MovedPermanently:
        case HttpStatus_Found:
        case HttpStatus_TemporaryRedirect:
            esp_http_client_set_redirection(client);
            client->redirect_counter ++;
            client->process_again = 1;
            break;
        case HttpStatus_Unauthorized:
            esp_http_client_add_auth(client);
    }
    return ESP_OK;
}
