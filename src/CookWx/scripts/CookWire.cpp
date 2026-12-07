#include "NetInterface/NetInterfaceAPI.h"
#include <emscripten/emscripten.h>

// 业务消息和摘要在本模块创建并释放，连接与文件流由 NetPeer 持有。
extern "C"
{
    EMSCRIPTEN_KEEPALIVE int32_t cookMessageCreate(NetInterfaceMessageHandle* handle)
    {
        return NetInterface::messageCreate(handle);
    }

    EMSCRIPTEN_KEEPALIVE void cookMessageDestroy(NetInterfaceMessageHandle handle)
    {
        NetInterface::messageDestroy(handle);
    }

    EMSCRIPTEN_KEEPALIVE int32_t cookMessageClear(NetInterfaceMessageHandle handle)
    {
        return NetInterface::messageClear(handle);
    }

    EMSCRIPTEN_KEEPALIVE int32_t cookMessageParse(NetInterfaceMessageHandle handle, const uint8_t* input, uint32_t size)
    {
        return NetInterface::messageParse(handle, input, size);
    }

    EMSCRIPTEN_KEEPALIVE int32_t cookMessageEncode(NetInterfaceMessageHandle handle, uint8_t* output, uint32_t capacity, uint32_t* required)
    {
        return NetInterface::messageEncode(handle, output, capacity, required);
    }

    EMSCRIPTEN_KEEPALIVE int32_t cookMessageSetValue(NetInterfaceMessageHandle handle, int32_t group, int32_t key, int32_t type, const uint8_t* value, uint32_t size)
    {
        return NetInterface::messageSetValue(handle, group, key, type, value, size);
    }

    EMSCRIPTEN_KEEPALIVE int32_t cookMessageGetValue(NetInterfaceMessageHandle handle, int32_t group, int32_t key, int32_t* type, uint8_t* output, uint32_t capacity, uint32_t* required)
    {
        return NetInterface::messageGetValue(handle, group, key, type, output, capacity, required);
    }

    EMSCRIPTEN_KEEPALIVE int32_t cookMessageSetCode(NetInterfaceMessageHandle handle, int32_t code, const uint8_t* error, uint32_t size)
    {
        return NetInterface::messageSetCode(handle, code, error, size);
    }

    EMSCRIPTEN_KEEPALIVE int32_t cookMessageGetCode(NetInterfaceMessageHandle handle, int32_t* code, uint8_t* error, uint32_t capacity, uint32_t* required)
    {
        return NetInterface::messageGetCode(handle, code, error, capacity, required);
    }

    EMSCRIPTEN_KEEPALIVE int32_t cookHashCreate(NetInterfaceHashHandle* handle)
    {
        return NetInterface::hashCreate(handle);
    }

    EMSCRIPTEN_KEEPALIVE int32_t cookHashUpdate(NetInterfaceHashHandle handle, const uint8_t* input, uint32_t size)
    {
        return NetInterface::hashUpdate(handle, input, size);
    }

    EMSCRIPTEN_KEEPALIVE int32_t cookHashFinish(NetInterfaceHashHandle handle, uint8_t* output, uint32_t capacity)
    {
        return NetInterface::hashFinish(handle, output, capacity);
    }

    EMSCRIPTEN_KEEPALIVE void cookHashDestroy(NetInterfaceHashHandle handle)
    {
        NetInterface::hashDestroy(handle);
    }
}