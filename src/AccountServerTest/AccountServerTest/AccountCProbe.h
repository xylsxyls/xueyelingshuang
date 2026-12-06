#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/** 纯C翻译单元验证公共入口，不包含C++或数据库实现头
@return 0通过，否则为失败步骤
*/
int32_t accountPureCProbe(void);

#ifdef __cplusplus
}
#endif