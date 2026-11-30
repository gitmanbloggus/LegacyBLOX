/*
    TLS for the connection to a server (mbedTLS 3, TLS 1.2), shared by the game
    and the server. Passwords and sign-ins only travel over it.

    The server makes itself a key and certificate the first time it runs. There
    is no certificate authority: the game remembers the fingerprint of each
    server's certificate the first time it connects, and refuses another one.
*/

#ifndef _NET_TLS_H_
#define _NET_TLS_H_

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <fcntl.h>
#include <unistd.h>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/ecp.h>
#include <mbedtls/entropy.h>
#include <mbedtls/md.h>
#include <mbedtls/pk.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

#define TLS_WRITE_MOST 4096

// Where mbedTLS reads random bytes on kernels without getrandom() (the N900,
// old Android). Its default, /dev/random, blocks for minutes on a quiet phone.
extern "C" const char *mbedtls_platform_dev_random;

static struct {
    bool ready = false, server = false;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context random;
    mbedtls_ssl_config client, serving;
    mbedtls_ssl_config web;                 // a public server, checked against the roots
    mbedtls_x509_crt roots;
    bool webReady = false;
    mbedtls_x509_crt cert;
    mbedtls_pk_context key;
} tlsShared;

// The two ciphers: ChaCha20 first, it is much quicker on phones without AES hardware.
static const int tlsCiphers[] = {
    MBEDTLS_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256,
    MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256, 0};

static bool tlsInit() {
    if (tlsShared.ready) return true;
    mbedtls_entropy_init(&tlsShared.entropy);
    mbedtls_ctr_drbg_init(&tlsShared.random);
    mbedtls_ssl_config_init(&tlsShared.client);
    mbedtls_ssl_config_init(&tlsShared.serving);
    mbedtls_x509_crt_init(&tlsShared.cert);
    mbedtls_pk_init(&tlsShared.key);
    mbedtls_platform_dev_random = "/dev/urandom";
    if (psa_crypto_init() != PSA_SUCCESS) return false;
    if (mbedtls_ctr_drbg_seed(&tlsShared.random, mbedtls_entropy_func, &tlsShared.entropy,
                              (const unsigned char *)"legacyblox", 10)) return false;
    mbedtls_ssl_config *c = &tlsShared.client;
    if (mbedtls_ssl_config_defaults(c, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT))
        return false;
    // The certificate is checked by its fingerprint, after the handshake
    mbedtls_ssl_conf_authmode(c, MBEDTLS_SSL_VERIFY_OPTIONAL);
    mbedtls_ssl_conf_rng(c, mbedtls_ctr_drbg_random, &tlsShared.random);
    mbedtls_ssl_conf_min_tls_version(c, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_max_tls_version(c, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_ciphersuites(c, tlsCiphers);
    tlsShared.ready = true;
    return true;
}

static std::string tlsHex(const unsigned char *p, size_t n) {
    static const char *digits = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; i++) { s += digits[p[i] >> 4]; s += digits[p[i] & 15]; }
    return s;
}

static std::string tlsSha256(const unsigned char *p, size_t n) {
    unsigned char out[32] = {0};
    mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), p, n, out);
    return tlsHex(out, 32);
}

static std::string tlsHmac(const std::string &key, const std::string &text) {
    unsigned char out[32] = {0};
    mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), (const unsigned char *)key.data(), key.size(),
                    (const unsigned char *)text.data(), text.size(), out);
    return tlsHex(out, 32);
}

#include "roots.h"

// For wss://: the certificate must be signed by one of the known authorities,
// be for the name asked for, and be in date.
static bool tlsWebInit() {
    if (tlsShared.webReady) return true;
    if (!tlsInit()) return false;
    mbedtls_ssl_config *c = &tlsShared.web;
    mbedtls_ssl_config_init(c);
    mbedtls_x509_crt_init(&tlsShared.roots);
    if (mbedtls_x509_crt_parse(&tlsShared.roots, (const unsigned char *)netRoots, sizeof(netRoots)) < 0 ||
        mbedtls_ssl_config_defaults(c, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT))
        return false;
#ifdef OB_SERVER
    // A server also trusts what its system does, for scripts' web requests
    mbedtls_x509_crt_parse_file(&tlsShared.roots, "/etc/ssl/certs/ca-certificates.crt");
#endif
#ifdef OB_HOST_DESKTOP_GL
    // Testing on a PC: one more authority, from a file
    if (const char *extra = getenv("OB_WEB_CA")) mbedtls_x509_crt_parse_file(&tlsShared.roots, extra);
#endif
    mbedtls_ssl_conf_authmode(c, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(c, &tlsShared.roots, nullptr);
    mbedtls_ssl_conf_rng(c, mbedtls_ctr_drbg_random, &tlsShared.random);
    mbedtls_ssl_conf_min_tls_version(c, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_max_tls_version(c, MBEDTLS_SSL_VERSION_TLS1_2);
    tlsShared.webReady = true;
    return true;
}

// ---- one connection ----------------------------------------------------------------

struct TlsLink {
    mbedtls_ssl_context ssl;
    int fd;
    bool connected = false;         // the handshake is done
    size_t pending = 0;             // a write that must be repeated
};

static int tlsSocketSend(void *p, const unsigned char *data, size_t n) {
    ssize_t r = send(*(int *)p, data, n, MSG_NOSIGNAL);
    if (r >= 0) return (int)r;
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? MBEDTLS_ERR_SSL_WANT_WRITE : -0x004E;
}

static int tlsSocketRecv(void *p, unsigned char *data, size_t n) {
    ssize_t r = recv(*(int *)p, data, n, 0);
    if (r >= 0) return (int)r;
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? MBEDTLS_ERR_SSL_WANT_READ : -0x004C;
}

static void tlsClose(TlsLink *l) {
    if (!l) return;
    if (l->connected) mbedtls_ssl_close_notify(&l->ssl);
    mbedtls_ssl_free(&l->ssl);
    delete l;
}

static TlsLink *tlsOpen(int fd, bool server) {
    if (!tlsInit() || (server && !tlsShared.server)) return nullptr;
    TlsLink *l = new TlsLink;
    l->fd = fd;
    mbedtls_ssl_init(&l->ssl);
    if (mbedtls_ssl_setup(&l->ssl, server ? &tlsShared.serving : &tlsShared.client) ||
        (!server && mbedtls_ssl_set_hostname(&l->ssl, nullptr))) {
        tlsClose(l);
        return nullptr;
    }
    mbedtls_ssl_set_bio(&l->ssl, &l->fd, tlsSocketSend, tlsSocketRecv, nullptr);
    return l;
}

static TlsLink *tlsOpenWeb(int fd, const std::string &host) {
    if (!tlsWebInit()) return nullptr;
    TlsLink *l = new TlsLink;
    l->fd = fd;
    mbedtls_ssl_init(&l->ssl);
    if (mbedtls_ssl_setup(&l->ssl, &tlsShared.web) || mbedtls_ssl_set_hostname(&l->ssl, host.c_str())) {
        tlsClose(l);
        return nullptr;
    }
    mbedtls_ssl_set_bio(&l->ssl, &l->fd, tlsSocketSend, tlsSocketRecv, nullptr);
    return l;
}

// 1: ready, 0: not yet, -1: failed.
static int tlsHandshake(TlsLink *l) {
    if (l->connected) return 1;
    int r = mbedtls_ssl_handshake(&l->ssl);
    if (r == 0) { l->connected = true; return 1; }
    return r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE ? 0 : -1;
}

// Bytes read, 0 if there are none now, -1 when the connection is over.
static int tlsRead(TlsLink *l, unsigned char *buf, size_t n) {
    int r = mbedtls_ssl_read(&l->ssl, buf, n);
    if (r > 0) return r;
    return r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE ? 0 : -1;
}

// Bytes taken from the buffer (which must keep starting with them while this
// returns 0), -1 when the connection is over.
static int tlsWrite(TlsLink *l, const unsigned char *buf, size_t n) {
    size_t most = l->pending ? l->pending : n > TLS_WRITE_MOST ? TLS_WRITE_MOST : n;
    int r = mbedtls_ssl_write(&l->ssl, buf, most);
    if (r >= 0) { l->pending = 0; return r; }
    if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) { l->pending = most; return 0; }
    return -1;
}

// The SHA-256 of the other side's certificate.
static std::string tlsFingerprint(TlsLink *l) {
    const mbedtls_x509_crt *c = mbedtls_ssl_get_peer_cert(&l->ssl);
    return c ? tlsSha256(c->raw.p, c->raw.len) : std::string();
}

#ifdef OB_SERVER
#include <mbedtls/x509_csr.h>

static bool tlsWriteFile(const std::string &path, const char *text) {
    int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return false;
    size_t n = strlen(text);
    bool ok = write(fd, text, n) == (ssize_t)n;
    return close(fd) == 0 && ok;
}

// A P-256 key and a certificate it signs itself, valid for a long time.
static bool tlsMakeKey(const std::string &keyPath, const std::string &certPath) {
    mbedtls_pk_context key;
    mbedtls_x509write_cert crt;
    mbedtls_pk_init(&key);
    mbedtls_x509write_crt_init(&crt);
    unsigned char serial[8], pem[4096];
    bool ok = !mbedtls_pk_setup(&key, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY)) &&
              !mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(key), mbedtls_ctr_drbg_random, &tlsShared.random) &&
              !mbedtls_ctr_drbg_random(&tlsShared.random, serial, sizeof(serial));
    if (ok) {
        serial[0] &= 0x7f;
        serial[0] |= 0x01;
        mbedtls_x509write_crt_set_version(&crt, MBEDTLS_X509_CRT_VERSION_3);
        mbedtls_x509write_crt_set_md_alg(&crt, MBEDTLS_MD_SHA256);
        mbedtls_x509write_crt_set_subject_key(&crt, &key);
        mbedtls_x509write_crt_set_issuer_key(&crt, &key);
        ok = !mbedtls_x509write_crt_set_subject_name(&crt, "CN=LegacyBLOX server") &&
             !mbedtls_x509write_crt_set_issuer_name(&crt, "CN=LegacyBLOX server") &&
             !mbedtls_x509write_crt_set_serial_raw(&crt, serial, sizeof(serial)) &&
             !mbedtls_x509write_crt_set_validity(&crt, "20000101000000", "20991231235959") &&
             !mbedtls_pk_write_key_pem(&key, pem, sizeof(pem)) && tlsWriteFile(keyPath, (const char *)pem) &&
             !mbedtls_x509write_crt_pem(&crt, pem, sizeof(pem), mbedtls_ctr_drbg_random, &tlsShared.random) &&
             tlsWriteFile(certPath, (const char *)pem);
    }
    mbedtls_x509write_crt_free(&crt);
    mbedtls_pk_free(&key);
    return ok;
}

// Load the server's key from its data folder, making one the first time.
static bool tlsServe(const std::string &dataDir, std::string &fingerprint) {
    if (!tlsInit()) return false;
    mkdir(dataDir.c_str(), 0700);
    std::string keyPath = dataDir + "/server.key", certPath = dataDir + "/server.crt";
    struct stat st;
    if (stat(keyPath.c_str(), &st) && stat(certPath.c_str(), &st) && !tlsMakeKey(keyPath, certPath)) return false;
    if (mbedtls_x509_crt_parse_file(&tlsShared.cert, certPath.c_str()) ||
        mbedtls_pk_parse_keyfile(&tlsShared.key, keyPath.c_str(), "", mbedtls_ctr_drbg_random, &tlsShared.random))
        return false;
    mbedtls_ssl_config *c = &tlsShared.serving;
    if (mbedtls_ssl_config_defaults(c, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT))
        return false;
    mbedtls_ssl_conf_rng(c, mbedtls_ctr_drbg_random, &tlsShared.random);
    mbedtls_ssl_conf_min_tls_version(c, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_max_tls_version(c, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_ciphersuites(c, tlsCiphers);
    if (mbedtls_ssl_conf_own_cert(c, &tlsShared.cert, &tlsShared.key)) return false;
    fingerprint = tlsSha256(tlsShared.cert.raw.p, tlsShared.cert.raw.len);
    tlsShared.server = true;
    return true;
}
#endif

#endif // _NET_TLS_H_
