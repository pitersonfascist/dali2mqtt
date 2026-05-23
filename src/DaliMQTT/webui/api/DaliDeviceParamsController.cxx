#include <dali/DaliDeviceController.hxx>
#include <dali/DaliAdapter.hxx>
#include <utils/StringUtils.hxx>
#include <utils/DaliLongAddrConversions.hxx>
#include "webui/WebUI.hxx"

namespace daliMQTT {

    static constexpr char TAG[] = "WebUIDeviceParams";

    // -------------------------------------------------------------------------
    // GET /api/dali/device/params?addr=AABBCC
    // Reads all standard parameters live from the DALI bus and returns them
    // together with DT8 capability flags from the in-memory cache.
    // -------------------------------------------------------------------------
    esp_err_t WebUI::api::DaliGetDeviceParamsHandler(httpd_req_t *req) {
        if (checkAuth(req) != ESP_OK) return ESP_FAIL;

        char query[64];
        char addr_param[16] = {};
        if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
            httpd_query_key_value(query, "addr", addr_param, sizeof(addr_param));
        }

        const auto long_addr_opt = utils::stringToLongAddress(addr_param);
        if (!long_addr_opt) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing or invalid 'addr' query parameter");
            return ESP_FAIL;
        }
        const DaliLongAddress_t long_addr = *long_addr_opt;

        const auto short_addr_opt = DaliDeviceController::Instance().getShortAddress(long_addr);
        if (!short_addr_opt) {
            httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Device not found");
            return ESP_FAIL;
        }
        const uint8_t sa = *short_addr_opt;

        auto& dali = DaliAdapter::Instance();

        const auto min_opt   = dali.sendQuery(DALI_ADDRESS_TYPE_SHORT, sa, DALI_COMMAND_QUERY_MIN_LEVEL);
        const auto max_opt   = dali.sendQuery(DALI_ADDRESS_TYPE_SHORT, sa, DALI_COMMAND_QUERY_MAX_LEVEL);
        const auto pon_opt   = dali.sendQuery(DALI_ADDRESS_TYPE_SHORT, sa, DALI_COMMAND_QUERY_POWER_ON_LEVEL);
        const auto sfl_opt   = dali.sendQuery(DALI_ADDRESS_TYPE_SHORT, sa, DALI_COMMAND_QUERY_SYSTEM_FAILURE_LEVEL);
        const auto fade_opt  = dali.sendQuery(DALI_ADDRESS_TYPE_SHORT, sa, DALI_COMMAND_QUERY_FADE_TIME_FADE_RATE);

        cJSON* root = cJSON_CreateObject();

        if (min_opt)   cJSON_AddNumberToObject(root, "min_level",            *min_opt);
        if (max_opt)   cJSON_AddNumberToObject(root, "max_level",            *max_opt);
        if (pon_opt)   cJSON_AddNumberToObject(root, "power_on_level",       *pon_opt);
        if (sfl_opt)   cJSON_AddNumberToObject(root, "system_failure_level", *sfl_opt);
        if (fade_opt) {
            cJSON_AddNumberToObject(root, "fade_time", (*fade_opt >> 4) & 0x0F);
            cJSON_AddNumberToObject(root, "fade_rate", *fade_opt & 0x0F);
        }

        // Include DT8 capability flags from the cached device state so the
        // frontend can decide which colour-temperature fields to show.
        const auto devices = DaliDeviceController::Instance().getDevices();
        if (const auto it = devices.find(long_addr); it != devices.end()) {
            if (const auto* gear = std::get_if<ControlGear>(&it->second)) {
                if (gear->color.has_value()) {
                    cJSON_AddBoolToObject(root, "supports_tc",  gear->color->supports_tc);
                    cJSON_AddBoolToObject(root, "supports_rgb", gear->color->supports_rgb);
                    if (gear->color->min_mireds.has_value())
                        cJSON_AddNumberToObject(root, "min_mireds", *gear->color->min_mireds);
                    if (gear->color->max_mireds.has_value())
                        cJSON_AddNumberToObject(root, "max_mireds", *gear->color->max_mireds);
                }
            }
        }

        char* json_str = cJSON_PrintUnformatted(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
        cJSON_Delete(root);
        free(json_str);
        return ESP_OK;
    }

    // -------------------------------------------------------------------------
    // POST /api/dali/device/params
    // Body: { "addr": "AABBCC", "fade_time": 5, "min_level": 2, ... }
    // Only fields present in the payload are written to the device.
    // -------------------------------------------------------------------------
    esp_err_t WebUI::api::DaliSetDeviceParamsHandler(httpd_req_t *req) {
        if (checkAuth(req) != ESP_OK) return ESP_FAIL;

        if (req->content_len == 0 || req->content_len >= 512) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid payload size");
            return ESP_FAIL;
        }

        std::vector<char> buf(req->content_len + 1, 0);
        if (httpd_req_recv(req, buf.data(), req->content_len) <= 0) return ESP_FAIL;

        cJSON* root = cJSON_Parse(buf.data());
        if (!cJSON_IsObject(root)) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
            cJSON_Delete(root);
            return ESP_FAIL;
        }

        const cJSON* addr_item = cJSON_GetObjectItem(root, "addr");
        if (!cJSON_IsString(addr_item)) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing 'addr' field");
            cJSON_Delete(root);
            return ESP_FAIL;
        }

        const auto long_addr_opt = utils::stringToLongAddress(addr_item->valuestring);
        if (!long_addr_opt) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid 'addr' value");
            cJSON_Delete(root);
            return ESP_FAIL;
        }
        const DaliLongAddress_t long_addr = *long_addr_opt;

        const auto short_addr_opt = DaliDeviceController::Instance().getShortAddress(long_addr);
        if (!short_addr_opt) {
            httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Device not found");
            cJSON_Delete(root);
            return ESP_FAIL;
        }
        const uint8_t sa = *short_addr_opt;

        auto& dali = DaliAdapter::Instance();
        DaliDeviceController::GearStaticParams patch;
        bool any_error = false;

        auto apply = [&](const char* key, auto setter, auto& patch_field, uint8_t min_val, uint8_t max_val) {
            const cJSON* item = cJSON_GetObjectItem(root, key);
            if (!cJSON_IsNumber(item)) return;
            const int v = item->valueint;
            if (v < min_val || v > max_val) {
                ESP_LOGW(TAG, "Value %d out of range [%d, %d] for '%s'", v, min_val, max_val, key);
                any_error = true;
                return;
            }
            if (setter(sa, static_cast<uint8_t>(v)) == ESP_OK) {
                patch_field = static_cast<uint8_t>(v);
            } else {
                ESP_LOGE(TAG, "Bus write failed for '%s'", key);
                any_error = true;
            }
        };

        apply("fade_time",            [&dali](uint8_t a, uint8_t v){ return dali.setFadeTime(a, v); },           patch.fade_time,             0, 15);
        apply("fade_rate",            [&dali](uint8_t a, uint8_t v){ return dali.setFadeRate(a, v); },           patch.fade_rate,             0, 15);
        apply("min_level",            [&dali](uint8_t a, uint8_t v){ return dali.setMinLevel(a, v); },           patch.min_level,             0, 254);
        apply("max_level",            [&dali](uint8_t a, uint8_t v){ return dali.setMaxLevel(a, v); },           patch.max_level,             0, 254);
        apply("power_on_level",       [&dali](uint8_t a, uint8_t v){ return dali.setPowerOnLevel(a, v); },       patch.power_on_level,        0, 255);
        apply("system_failure_level", [&dali](uint8_t a, uint8_t v){ return dali.setSystemFailureLevel(a, v); }, patch.system_failure_level,  0, 255);

        cJSON_Delete(root);

        DaliDeviceController::Instance().patchGearStaticParams(long_addr, patch);

        const char* resp = any_error
            ? R"({"status":"partial","message":"Some parameters could not be written to the device."})"
            : R"({"status":"ok","message":"Parameters saved."})";
        httpd_resp_set_type(req, "application/json");
        if (any_error) httpd_resp_set_status(req, "207 Multi-Status");
        httpd_resp_send(req, resp, HTTPD_RESP_USE_STRLEN);
        return ESP_OK;
    }

} // namespace daliMQTT
