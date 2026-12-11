#include "QssHelper.h"
#include "CStringManager/CStringManagerAPI.h"
#include <QPixmap>

std::wstring QssHelper::QColorToWString(const QColor& color)
{
	return CStringManager::Format(L"rgba(%d,%d,%d,%d)", color.red(), color.green(), color.blue(), color.alpha());
}

bool QssHelper::GetPicHeight(const std::wstring& path, qint32 count, std::vector<qint32>& vecHeight)
{
	if (count <= 0)
	{
		return false;
	}

	QString imgPath = QString::fromStdWString(path.c_str());
	QPixmap imgPixmap;
	if (imgPixmap.load(imgPath) == false)
	{
		return false;
	}

	qint32 imgHeight = imgPixmap.height();
	qint32 stepHeight = imgHeight / count;

	if (stepHeight == 0 || imgHeight % count != 0)
	{
		return false;
	}

	vecHeight.clear();
	for (size_t index = 0; index <= static_cast<size_t>(count); ++index)
	{
		vecHeight.push_back(static_cast<qint32>(index) * stepHeight);
	}


	return true;
}

template <typename QControl>
void QssHelper::init(const std::wstring& itemName, QControl* control)
{
	control->m_className = typeid(QControl).name();
	qint32 count = 6;
	while (count-- != 0)
	{
		control->m_className.pop_front();
	}
	control->m_itemName = itemName;
}

QColor QssHelper::GetQColorWithDefault(const QColor& dstColor, const QColor& srcColor)
{
	return (dstColor == QColor(0, 0, 0, 0)) ? srcColor : dstColor;
}

qint32 QssHelper::GetIntWithDefault(const qint32& dstInt, const qint32& srcInt)
{
	return (dstInt == -1) ? srcInt : dstInt;
}