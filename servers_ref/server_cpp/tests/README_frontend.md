# Frontend monitoring C++ adapter

`FrontendController` uses the same in-process C11 storage/metric core as `server_c`. See `../../server_c/tests/README_frontend.md` for the native dependencies and fixture contract. The source/header copy under this backend is compiled locally; it is not a runtime link to another server.

The Windows linked fixture exercises this actual controller, Drogon routing and existing permission helpers. Production lifecycle is registered in `main.cc`. Only ingestion opts into Drogon request streaming, so the 64 KiB collector limit does not lower the application's existing multipart upload limit. No separate service is launched.

MYSQL_PLUGIN_DIR may be required for dynamic Windows connector authentication plugins. Keep all existing database/account authentication unchanged.
