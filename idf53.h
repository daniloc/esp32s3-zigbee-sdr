#pragma once
// In the Arduino 3.1.3 build this IDF function is linked for the S3,
// but its prototype isn't in the exported S3 headers.
void esp_wifi_bt_power_domain_on(void);
