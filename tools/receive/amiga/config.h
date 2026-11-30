#ifndef CONFIG_H
#define CONFIG_H
void cfg_load(char *dir, unsigned cap);
int cfg_save(const char *dir);
void cfg_key_load(char *keys, unsigned cap);   /* the trusted keys, newest first (rx_upq_init) */
int cfg_key_save(const char *keys, const char *newest);   /* rx_trust_list's text and the newest key */
int cfg_browse_load(void);         /* ENV:/ENVARC:webadf/Browse: 1 on, else off */
int cfg_browse_save(int on);       /* 0 if ENVARC: took it */
int cfg_write_load(void);          /* ENV:/ENVARC:webadf/Write: 1 on, else off */
int cfg_write_save(int on);        /* 0 if ENVARC: took it */
#endif
