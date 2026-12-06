#include "AccountDatabaseTypes.h"

AccountIdentity::AccountIdentity() :
m_result(ACCOUNT_OK),
m_serverUtc(0),
m_sessionExpires(0),
m_vipUntil(0),
m_vipLevel(0),
m_slot(0),
m_product(0),
m_passwordChangeRequired(false)
{
}

AccountMathOrder::AccountMathOrder() :
m_result(ACCOUNT_OK),
m_product(0),
m_state(ACCOUNT_ORDER_CANCELLED),
m_attemptsLeft(0),
m_duration(0),
m_expires(0),
m_fulfilledUntil(0)
{
}