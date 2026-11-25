#ifndef LOGIN_H
#define LOGIN_H

bool login_prompt_username(char *out);
bool login_send_hello(int fd, const char *username);

#endif
