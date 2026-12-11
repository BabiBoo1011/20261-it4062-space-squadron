#ifndef LOGGER_H
#define LOGGER_H

void log_event(const char *tag, const char *msg);
void log_request(const char *addr, const char *user, const char *line, const char *reply);

#endif
