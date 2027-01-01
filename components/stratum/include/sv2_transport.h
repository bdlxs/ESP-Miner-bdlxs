#ifndef SV2_TRANSPORT_H
#define SV2_TRANSPORT_H

#include "esp_transport.h"

// Stratum V2 for the V1 code: a transport that speaks V1 lines on this side and
// encrypted V2 on the network, like the SSL transport does for TLS. Jobs, coin
// rules and coinbase decoding stay in one place.
//
// authority_key: base58 key of the pool. Empty: the pool is not verified.
esp_transport_handle_t sv2_transport_init(const char *authority_key);

// The socket under a transport made here.
int sv2_transport_get_socket(esp_transport_handle_t transport);

#endif
