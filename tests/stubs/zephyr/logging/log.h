/* Minimal Zephyr logging shim for host-side processor tests. */
#ifndef ROBA_TEST_ZEPHYR_LOG_H
#define ROBA_TEST_ZEPHYR_LOG_H

#define LOG_MODULE_DECLARE(...) extern int roba_test_log_module_decl
#define LOG_MODULE_REGISTER(...) extern int roba_test_log_module_decl
#define LOG_DBG(...) ((void)0)
#define LOG_INF(...) ((void)0)
#define LOG_WRN(...) ((void)0)
#define LOG_ERR(...) ((void)0)

#endif
