#!/bin/bash
set -e
xueyelingshuang="${CLOUD_REBUILD_SDK_ROOT:-${xueyelingshuang:-${XUEYELINGSHUANG:?}}}"
xueyelingshuang="${xueyelingshuang//\\//}"
# 与 CMakeLists.txt 保持同一组内部头清理名单。
private_headers=(
    NetSenderServerLeaseContext.h
    NetSenderGatewaySnapshot.h
    NetSenderGatewayRegistry.h
    NetSenderGatewayCoordinator.h
    NetSenderGatewayLaunch.h
    NetSenderGatewayState.h
    NetSenderGatewayTypes.h
    NetSenderIpc.h
    NetSenderIpcState.h
    NetSenderLegacyState.h
    NetSenderLinkState.h
    NetSenderLocalBuffer.h
    NetSenderLocalHub.h
    NetSenderLocalState.h
    NetSenderMacroDll.h
    NetSenderMacroLib.h
    NetSenderMemory.h
    NetSenderMemory.inl
    NetSenderServiceGatewayHelper.h
    NetSenderServiceGatewayHelper.inl
    NetSenderServiceGatewayState.h
    NetSenderServiceManaged.h
    NetSenderServiceProxyState.h
    NetSenderServiceQueue.h
    NetSenderServiceState.h
)
for header in "${private_headers[@]}"; do
    rm -f -- "$xueyelingshuang/include/NetSender/$header"
done