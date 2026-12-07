'use strict'

// Cook业务字段；帧、RPC、protobuf和TLS均由共享NetInterface处理。
module.exports = Object.freeze({
  REQUEST: 61000, FILE_INFO: 61001, METHOD: 51000, URI: 51001, HEADERS: 51002,
  BODY: 51003, STATUS: 51004, CONTENT_TYPE: 51005, PROOF: 51006, NICKNAME: 51007
})