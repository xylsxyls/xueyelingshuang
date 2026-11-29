#pragma once
#include "NetWorkMacro.h"
#include "NetInterface/NetInterfaceAPI.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#define NET_WORK_C_EXPORT EMSCRIPTEN_KEEPALIVE
#else
#define NET_WORK_C_EXPORT
#endif

#ifdef __cplusplus
extern "C"
{
#endif

    /** 查询本模块实际指针字节；64位业务编号始终使用uint64_t
    @return 4或8
    */
    NET_WORK_C_EXPORT NetWorkAPI uint32_t netWorkPointerBytes(void);

    /** 程序入口选择默认字节宿主，必须先于任何网络工作执行者或实例创建
    @param [in] functions 非空的完整 v1 表。登记后不可更换，context 及其引用须有效至所有宿主调用结束，包括最后一个套接字释放后的 netWorkRandomBytes 和新实例创建
    @return NI_OK 表示配置完成。原生端先登记字节宿主，再按需登记文件工厂；后一步失败时返回其错误，已登记的字节宿主继续生效
    */
    NET_WORK_C_EXPORT NetWorkAPI int32_t netWorkConfigureHost(const NetHostFunctions* functions);

    /** 由已配置宿主读取密码学随机，不建立连接或进行弱随机回退
    @param [out] output size非零时不可空，失败清理有效范围
    @param [in] size 0至8192，非法范围不访问输出
    @return OK、INVALID_ARGUMENT或INVALID_STATE；缺少强随机为失败
    */
    NET_WORK_C_EXPORT NetWorkAPI int32_t netWorkRandomBytes(uint8_t* output, uint32_t size);

    /** 应用启动时确保Peer具有文件后端，保留已经显式配置的宿主工厂
    @return 原生OK或错误；Wasm为NOT_SUPPORTED。须在创建实例及工作执行者之前调用
    */
    NET_WORK_C_EXPORT NetWorkAPI int32_t netWorkConfigureNativeFileIo(void);

#ifdef __cplusplus
}
#endif