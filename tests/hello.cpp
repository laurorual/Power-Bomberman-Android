#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>
#include <locale>
#include <thread>
#include <cctype>
#include <cmath>
#include <sys/stat.h>
int main(int c,char**v){
  std::ostringstream o; o<<1.5<<" "<<std::hex<<255; std::cout<<"iostream "<<o.str()<<std::endl;
  int x=0; std::thread t([&]{x=7;}); t.join(); printf("thread %d\n",x);
  try{ throw std::string("ok"); }catch(std::string&s){ printf("exception %s\n",s.c_str()); }
  struct stat s; int r=stat(v[0],&s); printf("stat %d %ld\n", r,(long)s.st_size);
  int a;float f; sscanf("12 3.5","%d %f",&a,&f); printf("scanf %d %g ctype %d %c\n",a,f,!!isalpha('q'),toupper('q'));
  printf("sin %.17g\n",std::sin(1.0)); fprintf(stdout,"end\n"); return 3; }
// what glibc and bionic do differently under the same name
#include <malloc.h>
#include <glob.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <signal.h>
#include <unistd.h>
#include <cstring>
static void on(int s, siginfo_t *i, void *) { printf("signal %d %d\n", s, i && i->si_signo == s); fflush(stdout); }
__attribute__((constructor)) static void differences() {
  struct { struct mallinfo m; int guard[16]; } a; memset(&a, 0x55, sizeof a); a.m = mallinfo(); printf("mallinfo %d\n", a.guard[0] == 0x55555555 && a.guard[9] == 0x55555555);
  volatile int before[12]; for (int i = 0; i < 12; i++) before[i] = i; struct mallinfo m = mallinfo(); int ok = m.uordblks >= 0; for (int i = 0; i < 12; i++) ok &= before[i] == i; printf("mallinfo %d\n", ok);
  printf("page %ld cpus %d\n", sysconf(_SC_PAGESIZE), sysconf(_SC_NPROCESSORS_ONLN) > 0);
  glob_t g; int r = glob("hell*", 0, 0, &g); printf("glob %d %zu %s\n", r, g.gl_pathc, r ? "" : g.gl_pathv[0]); if (!r) globfree(&g);
  addrinfo h = {}, *res = 0; h.ai_flags = AI_NUMERICHOST | AI_NUMERICSERV; h.ai_socktype = SOCK_STREAM; r = getaddrinfo("127.0.0.1", "80", &h, &res);
  printf("addrinfo %d %s\n", r, r ? gai_strerror(r) : inet_ntoa(((sockaddr_in *)res->ai_addr)->sin_addr));
  if (!r) { char b[64], s[16]; r = getnameinfo(res->ai_addr, res->ai_addrlen, b, 64, s, 16, NI_NUMERICHOST | NI_NUMERICSERV); printf("nameinfo %d %s %s\n", r, b, s); freeaddrinfo(res); }
  struct sigaction sa = {}; sa.sa_sigaction = on; sa.sa_flags = SA_SIGINFO; sigaction(SIGUSR1, &sa, 0); raise(SIGUSR1);
}
#include <cstdlib>
__attribute__((constructor)) static void sorting() {   // glibc's qsort is stable, also when the comparison only says "greater"
  int v[200]; for (int i = 0; i < 200; i++) v[i] = (i * 7919 % 50) << 16 | i;
  qsort(v, 200, sizeof *v, [](const void *a, const void *b) { return int(*(const int *)a >> 16 > *(const int *)b >> 16); });
  int ok = 1; for (int i = 1; i < 200; i++) ok &= v[i - 1] < v[i]; printf("qsort %d\n", ok);
}
