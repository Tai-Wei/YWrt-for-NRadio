
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <termios.h>
#include <errno.h>
#include <time.h>
#include <sys/select.h>

static int fd = -1;

static long long now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

struct resp {
	int ok;
	int err;
	int cme4;
	int real;
	char out[4096];
};

static int open_raw(const char *dev)
{
	struct termios t;

	fd = open(dev, O_RDWR | O_NOCTTY | O_NONBLOCK);
	if (fd < 0)
		return -1;
	if (tcgetattr(fd, &t) < 0) {
		close(fd);
		fd = -1;
		return -1;
	}
	cfmakeraw(&t);
	t.c_cflag |= (CLOCAL | CREAD);
	t.c_cflag &= ~CRTSCTS;
	cfsetispeed(&t, B115200);
	cfsetospeed(&t, B115200);
	t.c_cc[VMIN] = 0;
	t.c_cc[VTIME] = 0;
	if (tcsetattr(fd, TCSANOW, &t) < 0) {
		close(fd);
		fd = -1;
		return -1;
	}
	tcflush(fd, TCIFLUSH);
	return 0;
}

static int is_cme4(const char *s)
{
	return strstr(s, "CME ERROR: 4") || strstr(s, "CMS ERROR: 4");
}

static int is_cme_any(const char *s)
{
	return strstr(s, "CME ERROR") || strstr(s, "CMS ERROR");
}

static int is_real_line(const char *s)
{
	return strstr(s, "Manufacturer") || strstr(s, "Model:") ||
	       strstr(s, "Revision");
}

static void trim_line(char *s)
{
	int n = (int)strlen(s);

	while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n' ||
			 s[n - 1] == ' ' || s[n - 1] == '\t'))
		s[--n] = 0;
	while (*s == ' ' || *s == '\t')
		memmove(s, s + 1, strlen(s));
}

static void out_line(struct resp *r, const char *line)
{
	size_t cur = strlen(r->out);
	size_t l = strlen(line);

	if (cur + l + 2 >= sizeof(r->out))
		return;
	memcpy(r->out + cur, line, l);
	r->out[cur + l] = '\n';
	r->out[cur + l + 1] = 0;
}

static void run_once(int timeout_ms, const char *cmd, struct resp *r)
{
	char line[512];
	int ll = 0;
	int i;
	long long end;

	memset(r, 0, sizeof(*r));
	if (fd < 0)
		return;

	tcflush(fd, TCIFLUSH);
	{
		char out[520];
		int len = snprintf(out, sizeof(out), "%s\r", cmd);
		if (len > 0)
			(void)!write(fd, out, (size_t)len);
	}

	end = now_ms() + timeout_ms;
	while (now_ms() < end && !r->ok && !r->err) {
		fd_set rf;
		struct timeval tv;
		char buf[1024];
		int n, left;

		left = (int)(end - now_ms());
		if (left < 0)
			left = 0;
		if (left > 150)
			left = 150;
		FD_ZERO(&rf);
		FD_SET(fd, &rf);
		tv.tv_sec = left / 1000;
		tv.tv_usec = (left % 1000) * 1000;
		if (select(fd + 1, &rf, NULL, NULL, &tv) <= 0)
			continue;
		n = (int)read(fd, buf, sizeof(buf));
		if (n <= 0)
			continue;
		for (i = 0; i < n && !r->ok && !r->err; i++) {
			char c = buf[i];
			if (c == '\r' || c == '\n') {
				if (ll <= 0)
					continue;
				line[ll] = 0;
				ll = 0;
				trim_line(line);
				if (!line[0])
					continue;
				if (!strcmp(line, cmd))
					continue;
				if (is_cme4(line)) {
					r->cme4++;
					continue;
				}
				if (!strcmp(line, "OK")) {
					r->ok = 1;
					out_line(r, "OK");
					break;
				}
				if (!strcmp(line, "ERROR") || is_cme_any(line)) {
					r->err = 1;
					out_line(r, line);
					break;
				}
				if (is_real_line(line))
					r->real = 1;
				out_line(r, line);
			} else if (ll < (int)sizeof(line) - 1) {
				line[ll++] = c;
			}
		}
	}
}

static int run_cmd(int timeout_ms, const char *cmd, struct resp *out)
{
	int attempt;
	struct resp r;

	memset(&r, 0, sizeof(r));
	if (timeout_ms < 1000)
		timeout_ms = 1000;
	if (timeout_ms > 8000)
		timeout_ms = 8000;
	for (attempt = 0; attempt < 3; attempt++) {
		run_once(timeout_ms, cmd, &r);
		if (r.ok)
			break;
		if (r.err)
			break;
		usleep(300000);
	}
	*out = r;
	return r.ok ? 0 : 1;
}

static int cmd_run(int argc, char **argv)
{
	int timeout_ms;
	char cmd[512];
	struct resp r;
	int i, rc;

	if (argc < 5) {
		fprintf(stderr, "usage: %s <dev> run <timeout_ms> <command...>\n", argv[0]);
		return 2;
	}
	timeout_ms = atoi(argv[3]);
	cmd[0] = 0;
	for (i = 4; i < argc; i++) {
		if (i > 4)
			strncat(cmd, " ", sizeof(cmd) - strlen(cmd) - 1);
		strncat(cmd, argv[i], sizeof(cmd) - strlen(cmd) - 1);
	}
	if (open_raw(argv[1]) < 0)
		return 2;
	rc = run_cmd(timeout_ms, cmd, &r);
	fputs(r.out, stdout);
	close(fd);
	fd = -1;
	return rc ? 1 : 0;
}

static int cmd_probe(int argc, char **argv)
{
	int timeout_ms = 4000;
	int attempt;
	struct resp r;

	if (argc >= 4)
		timeout_ms = atoi(argv[3]);
	if (timeout_ms < 1000)
		timeout_ms = 1000;
	if (open_raw(argv[1]) < 0)
		return 2;
	for (attempt = 0; attempt < 3; attempt++) {
		run_once(400, "ATE1", &r);
		usleep(100000);
		run_once(timeout_ms, "ATI", &r);
		if (r.ok && r.real && !r.err) {
			close(fd);
			fd = -1;
			return 0;
		}
		usleep(300000);
	}
	close(fd);
	fd = -1;
	return 1;
}

int main(int argc, char **argv)
{
	if (argc < 3) {
		fprintf(stderr, "usage: %s <dev> run <timeout_ms> <command...> | probe <timeout_ms>\n", argv[0]);
		return 2;
	}
	if (!strcmp(argv[2], "run"))
		return cmd_run(argc, argv);
	if (!strcmp(argv[2], "probe"))
		return cmd_probe(argc, argv);
	fprintf(stderr, "unknown mode: %s\n", argv[2]);
	return 2;
}
