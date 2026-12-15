# TASK-005 – Native MQTT connectivity

Read HERMES_WORKING_RULES.md. Branch feature/mqtt-probe from feature/display-investigation.

Goal: prove native C MQTT connectivity from Samsung YP-G70 to existing broker on X240, 192.168.1.118, assumed TCP 1883, no username/password. Confirm connectivity; do not change broker, Wi-Fi configuration, Node-RED or PLC. Ask human to wake/connect device if necessary.

Compare small maintained C MQTT libraries for static ARMv7 glibc build and Linux 2.6.35.7 compatibility, licensing, dependencies, reconnect and nonblocking integration with future LVGL loop. Choose and justify one, pin exact revision, reproducible build without vendoring generated binaries. Keep existing application unchanged. Build standalone probe, deploy only under /data/local/tmp, test subscribe/publish roundtrip with unique client ID and unique isolated topic under ypg70/test/ (non-retained, harmless payload, bounded timeout). Never publish to PLC, Zigbee or existing control topics. Verify disconnect and cleanup, report actual results, distinguish host and device tests. No root, system changes or package installs without approval. Document build, run, dependencies and future integration proposal. Commit sources/tests and reports/TASK-005_mqtt_probe.md, push branch, no merge. Final line KÉSZ or ELAKADT.
