#pragma once
#ifdef _WIN32
/** 当前Guard监督者的创建、完整身份、授权、监视、关闭和回收边界
@return 全部故障及唯一监视归还判定满足时0
*/
int TestClientGuardOwned();
#endif