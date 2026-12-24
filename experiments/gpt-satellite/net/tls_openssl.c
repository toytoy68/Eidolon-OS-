#define _POSIX_C_SOURCE 200809L
#include "tls_openssl.h"
#include <openssl/err.h>
#include <openssl/rand.h>
#include <openssl/x509v3.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
enum { TCP_CONNECT=1,TLS_HANDSHAKE,ESTABLISHED };
void sat_tls_init(SatTls*t){memset(t,0,sizeof *t);t->fd=-1;}
void sat_tls_close(SatTls*t){
    if(t->ssl)SSL_free(t->ssl);
    if(t->ctx)SSL_CTX_free(t->ctx);
    if(t->fd>=0)close(t->fd);
    sat_tls_init(t);
}
static int hexval(char c){if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;if(c>='A'&&c<='F')return c-'A'+10;return -1;}
static int read_pin(SatTls*t,const char*p){
    if(!p||strlen(p)!=64)return -1;
    for(int i=0;i<32;i++){int a=hexval(p[2*i]),b=hexval(p[2*i+1]);if(a<0||b<0)return -1;t->pin[i]=(uint8_t)(a*16+b);}
    return 0;
}
static int check_pin(SatTls*t){
    X509 *cert=SSL_get1_peer_certificate(t->ssl);
    if(!cert)return -1;
    unsigned char *der=NULL,hash[EVP_MAX_MD_SIZE];unsigned len=0;
    X509_PUBKEY *pk=X509_get_X509_PUBKEY(cert);
    int n=pk?i2d_X509_PUBKEY(pk,&der):-1;
    int ok=n>0&&EVP_Digest(der,(size_t)n,hash,&len,EVP_sha256(),NULL)==1&&len==32&&CRYPTO_memcmp(hash,t->pin,32)==0;
    OPENSSL_free(der);X509_free(cert);return ok?0:-1;
}
int sat_tls_open(SatTls*t,const char*ip,int port,const char*name,const char*ca,
                 const char*cert,const char*key,const char*pin_hex,uint64_t now){
    struct sockaddr_in a;memset(&a,0,sizeof a);a.sin_family=AF_INET;
    if(t->phase||t->fd>=0||!ip||!name||!*name||!ca||!cert||!key||port<1||port>65535||
       now>UINT64_MAX-5000||inet_pton(AF_INET,ip,&a.sin_addr)!=1||read_pin(t,pin_hex)||RAND_status()!=1)return -1;
    a.sin_port=htons((uint16_t)port);
    t->ctx=SSL_CTX_new(TLS_client_method());
    if(!t->ctx)goto bad;
    if(!SSL_CTX_set_min_proto_version(t->ctx,TLS1_3_VERSION)||!SSL_CTX_set_max_proto_version(t->ctx,TLS1_3_VERSION))goto bad;
    SSL_CTX_set_verify(t->ctx,SSL_VERIFY_PEER,NULL);
    SSL_CTX_set_options(t->ctx,SSL_OP_NO_TICKET);
    if(SSL_CTX_load_verify_locations(t->ctx,ca,NULL)!=1||SSL_CTX_use_certificate_chain_file(t->ctx,cert)!=1||
       SSL_CTX_use_PrivateKey_file(t->ctx,key,SSL_FILETYPE_PEM)!=1||SSL_CTX_check_private_key(t->ctx)!=1)goto bad;
    t->fd=socket(AF_INET,SOCK_STREAM,0);
    if(t->fd<0||fcntl(t->fd,F_SETFD,FD_CLOEXEC)<0||fcntl(t->fd,F_SETFL,O_NONBLOCK)<0)goto bad;
    t->ssl=SSL_new(t->ctx);
    if(!t->ssl||SSL_set_fd(t->ssl,t->fd)!=1||SSL_set_tlsext_host_name(t->ssl,name)!=1||SSL_set1_host(t->ssl,name)!=1)goto bad;
    SSL_set_hostflags(t->ssl,X509_CHECK_FLAG_NO_WILDCARDS|X509_CHECK_FLAG_NEVER_CHECK_SUBJECT);
    int r=connect(t->fd,(struct sockaddr*)&a,sizeof a);
    if(r==0)t->phase=TLS_HANDSHAKE;
    else if(errno==EINPROGRESS)t->phase=TCP_CONNECT;
    else goto bad;
    t->deadline=now+5000;return 0;
bad:sat_tls_close(t);return -1;
}
static int want(SatTls*t,int ret){
    int e=SSL_get_error(t->ssl,ret);return e==SSL_ERROR_WANT_READ||e==SSL_ERROR_WANT_WRITE;
}
int sat_tls_queue(SatTls*t,const SatFrame*f,uint64_t deadline){
    if(t->phase!=ESTABLISHED||t->awaiting)return -1;
    t->tx_n=sat_encode(f,t->tx);if(!t->tx_n)return -1;
    t->tx_off=0;t->rx_n=0;t->rx_need=SAT_HEADER;t->deadline=deadline;t->awaiting=1;return 0;
}
int sat_tls_step(SatTls*t,uint64_t now,SatFrame*out){
    if(!t->phase||((t->phase!=ESTABLISHED||t->awaiting)&&now>=t->deadline))return -1;
    if(t->phase==TCP_CONNECT){
        struct pollfd p={t->fd,POLLOUT,0};int r=poll(&p,1,0);
        if(r<0)return errno==EINTR?0:-1;
        if(!r)return 0;
        int err=0;socklen_t len=sizeof err;
        if(getsockopt(t->fd,SOL_SOCKET,SO_ERROR,&err,&len)||err)return -1;
        t->phase=TLS_HANDSHAKE;
    }
    if(t->phase==TLS_HANDSHAKE){
        ERR_clear_error();int r=SSL_connect(t->ssl);
        if(r!=1)return want(t,r)?0:-1;
        if(SSL_get_verify_result(t->ssl)!=X509_V_OK||check_pin(t))return -1;
        t->phase=ESTABLISHED;t->deadline=0;return 1;
    }
    if(!t->awaiting){
        /* Refuse any application data when no request exists. Read once on
         * a nonblocking socket; WANT_READ is the normal idle condition. */
        unsigned char byte;
        ERR_clear_error();int r=SSL_read(t->ssl,&byte,1);
        if(r>0)return -1;
        return SSL_get_error(t->ssl,r)==SSL_ERROR_WANT_READ?0:-1;
    }
    if(t->tx_off<t->tx_n){
        ERR_clear_error();int r=SSL_write(t->ssl,t->tx+t->tx_off,(int)(t->tx_n-t->tx_off));
        if(r<=0)return want(t,r)?0:-1;
        t->tx_off+=(size_t)r;return 0;
    }
    ERR_clear_error();int r=SSL_read(t->ssl,t->rx+t->rx_n,(int)(t->rx_need-t->rx_n));
    if(r<=0)return want(t,r)?0:-1;
    t->rx_n+=(size_t)r;
    if(t->rx_n<t->rx_need)return 0;
    if(t->rx_need==SAT_HEADER){
        t->rx_need=sat_wire_size(t->rx);if(!t->rx_need)return -1;
        if(t->rx_n<t->rx_need)return 0;
    }
    if(sat_decode(t->rx,t->rx_n,out))return -1;
    t->awaiting=0;t->deadline=0;return 2;
}
