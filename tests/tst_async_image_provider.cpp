#include "tst_async_image_provider.h"

#include <QTest>

void AsyncImageProviderTest::initTestCase()
{
    qputenv("LICASA_TRACE_FAST_PNM", QByteArrayLiteral("1"));
}

QTEST_MAIN(AsyncImageProviderTest)
