#include "FileCollector.h"
#include <algorithm>
#include <atomic>
#include <functional>
#include <thread>
#include <gtest/gtest.h>

namespace
{

//содержимое тестового файла: байт на позиции j равен (j + fileId) % 256,
//поэтому у разных файлов разное содержимое и путаница между файлами будет видна
std::vector<uint8_t> MakeExpected(uint32_t fileId, size_t size)
{
    std::vector<uint8_t> expected(size);
    for (size_t j = 0; j < size; ++j)
    {
        expected[j] = static_cast<uint8_t>((j + fileId) % 256);
    }
    return expected;
}

//шлёт весь файл однобайтовыми чанками
void SendWholeFile(FileCollector& collector, uint32_t fileId, size_t size)
{
    for (size_t j = 0; j < size; ++j)
    {
        collector.OnNewChunk(fileId, j, {static_cast<uint8_t>((j + fileId) % 256)});
    }
}

//запускает count потоков, поток номер i выполняет func(i)
std::vector<std::thread> StartThreads(uint32_t count, const std::function<void(uint32_t)>& func)
{
    std::vector<std::thread> threads;
    threads.reserve(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        threads.emplace_back(func, i);
    }
    return threads;
}

//ждёт завершения всех потоков
void JoinAll(std::vector<std::thread>& threads)
{
    for (auto& thread : threads)
    {
        thread.join();
    }
}

} // namespace

//пример из условия, но каждый чанк приходит из своего потока
TEST(ConcurrencyFileCollector, ExampleFromTaskInThreads)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    collector.CollectFile(fileId, 10);

    std::thread t1([&] { collector.OnNewChunk(fileId, 0, {'A', 'B', 'C', 'D'}); });
    std::thread t2([&] { collector.OnNewChunk(fileId, 2, {'C', 'D', 'E', 'F'}); });
    std::thread t3([&] { collector.OnNewChunk(fileId, 6, {'G', 'H', 'I', 'J'}); });

    t1.join();
    t2.join();
    t3.join();

    const std::vector<uint8_t> expected = {'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J'};
    ASSERT_NE(collector.GetFile(fileId), nullptr);
    EXPECT_EQ(*collector.GetFile(fileId), expected);
}

//4 потока одновременно шлют весь файл побайтно: каждая позиция должна засчитаться ровно один раз
TEST(ConcurrencyFileCollector, ManyThreadsSendSameBytes)
{
    FileCollector collector;
    const uint32_t fileId = 1;
    const size_t size = 100000;

    collector.CollectFile(fileId, size);

    auto threads = StartThreads(4, [&](uint32_t)
    {
        SendWholeFile(collector, fileId, size);
    });
    JoinAll(threads);

    ASSERT_NE(collector.GetFile(fileId), nullptr);
    EXPECT_EQ(*collector.GetFile(fileId), MakeExpected(fileId, size));
}

//8 потоков одновременно собирают 8 файлов, каждый поток пишет во все файлы
TEST(ConcurrencyFileCollector, ManyThreadsManyFiles)
{
    FileCollector collector;
    const uint32_t fileCount = 8;
    const size_t size = 10000;

    //создаем 8 файлов
    for (uint32_t fileId = 0; fileId < fileCount; ++fileId)
    {
        collector.CollectFile(fileId, size);
    }

    auto threads = StartThreads(8, [&](uint32_t i)
    {
        //поток i начинает с файла i, чтобы потоки были распределены по разным файлам
        for (uint32_t j = 0; j < fileCount; ++j)
        {
            SendWholeFile(collector, (i + j) % fileCount, size);
        }
    });
    JoinAll(threads);

    for (uint32_t fileId = 0; fileId < fileCount; ++fileId)
    {
        ASSERT_NE(collector.GetFile(fileId), nullptr) << "fileId = " << fileId;
        EXPECT_EQ(*collector.GetFile(fileId), MakeExpected(fileId, size)) << "fileId = " << fileId;
    }
}

//проверяет, что вставка в мапу (exclusive-блокировка) не ломает параллельную работу с другими файлами
TEST(ConcurrencyFileCollector, CollectFileDuringChunks)
{
    FileCollector collector;

    const uint32_t fileCount = 64;
    const uint32_t threadCount = 8;
    const size_t size = 2000;

    auto threads = StartThreads(threadCount, [&](uint32_t t)
    {
        for (uint32_t fileId = t; fileId < fileCount; fileId += threadCount)
        {
            //регистрируем файл прямо внутри потока, пока другие потоки уже работают
            collector.CollectFile(fileId, size);
            SendWholeFile(collector, fileId, size);
        }
    });
    JoinAll(threads);

    for (uint32_t fileId = 0; fileId < fileCount; ++fileId)
    {
        ASSERT_NE(collector.GetFile(fileId), nullptr) << "fileId = " << fileId;
        EXPECT_EQ(*collector.GetFile(fileId), MakeExpected(fileId, size)) << "fileId = " << fileId;
    }
}

//читатели вызывают GetFile, пока писатели собирают файл:
//GetFile должен вернуть либо nullptr, либо полностью правильный файл, но не "полуфайл"
TEST(ConcurrencyFileCollector, GetFileDuringWrites)
{
    FileCollector collector;
    const uint32_t fileId = 1;
    const size_t size = 100000;

    collector.CollectFile(fileId, size);

    const std::vector<uint8_t> expected = MakeExpected(fileId, size);

    std::atomic writersDone = false;  //писатели закончили - читателям пора остановиться
    std::atomic wrongResults = 0;     //сколько раз GetFile вернул неправильный файл

    //читатели крутят GetFile, пока не получат файл или пока писатели не закончат
    auto readers = StartThreads(4, [&](uint32_t)
    {
        while (!writersDone)
        {
            const auto file = collector.GetFile(fileId);
            if (file != nullptr)
            {
                if (*file != expected)
                {
                    ++wrongResults;
                }
                break;
            }
        }
    });

    //писатели шлют весь файл побайтно
    auto writers = StartThreads(4, [&](uint32_t)
    {
        SendWholeFile(collector, fileId, size);
    });

    JoinAll(writers);

    //флаг ставим только после join писателей, иначе читатели могут остановиться слишком рано
    writersDone = true;

    JoinAll(readers);

    EXPECT_EQ(wrongResults, 0);
    ASSERT_NE(collector.GetFile(fileId), nullptr);
    EXPECT_EQ(*collector.GetFile(fileId), expected);
}

//читатели вызывают ReadFile, пока писатели собирают файл:
//всё, что ReadFile отдал, должно совпадать с настоящим содержимым файла
TEST(ConcurrencyFileCollector, ReadFileDuringWrites)
{
    FileCollector collector;
    const uint32_t fileId = 1;
    const size_t size = 20000;

    collector.CollectFile(fileId, size);

    const std::vector<uint8_t> expected = MakeExpected(fileId, size);

    std::atomic writersDone = false;  //писатели закончили - читателям пора остановиться
    std::atomic wrongResults = 0;     //сколько раз ReadFile вернул неправильные байты

    //читатели крутят ReadFile с начала файла, пока писатели не закончат
    auto readers = StartThreads(2, [&](uint32_t)
    {
        //буфер небольшой: ReadFile копирует под мьютексом файла, и большой буфер надолго блокировал бы писателей
        std::vector<uint8_t> buf(4096);
        size_t pos = 0;
        while (!writersDone)
        {
            const size_t read = collector.ReadFile(fileId, pos, buf);
            if (!std::equal(buf.begin(), buf.begin() + read, expected.begin() + pos))
            {
                ++wrongResults;
            }

            //идём по файлу дальше, а дойдя до конца - начинаем сначала
            pos = (pos + read) % size;

            //отдаём процессор, чтобы читатели в плотном цикле не отбирали мьютекс файла у писателей
            std::this_thread::yield();
        }
    });

    //писатели шлют весь файл побайтно
    auto writers = StartThreads(4, [&](uint32_t)
    {
        SendWholeFile(collector, fileId, size);
    });

    JoinAll(writers);

    //флаг ставим только после join писателей, иначе читатели могут остановиться слишком рано
    writersDone = true;

    JoinAll(readers);

    EXPECT_EQ(wrongResults, 0);

    //после сборки ReadFile отдаёт весь файл
    std::vector<uint8_t> buf(size);
    ASSERT_EQ(collector.ReadFile(fileId, 0, buf), size);
    EXPECT_EQ(buf, expected);
}
