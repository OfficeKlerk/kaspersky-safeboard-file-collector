#include "FileCollector.h"

#include <gtest/gtest.h>

#include <cstdint>

//файл размером 10 байт должен собраться в [A, B, C, D, E, F, G, H, I, J]
TEST(FileCollector, ExampleFromTask)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    collector.CollectFile(fileId, 10);
    collector.OnNewChunk(fileId, 0, {'A', 'B', 'C', 'D'}); //первые 4 байта
    collector.OnNewChunk(fileId, 2, {'C', 'D', 'E', 'F'}); //пересекается с предыдущим
    collector.OnNewChunk(fileId, 6, {'G', 'H', 'I', 'J'}); //не пересекается с предыдущими

    const std::vector<uint8_t> expected{'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J'};
    ASSERT_NE(collector.GetFile(fileId), nullptr);
    EXPECT_EQ(*collector.GetFile(fileId), expected);
}

//GetFile вернет nullptr, если пришли не все чанки
TEST(FileCollector, GetFileReturnsNullWhenFileIncomplete)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    collector.CollectFile(fileId, 10);
    collector.OnNewChunk(fileId, 0, {'A', 'B', 'C', 'D'}); 
    collector.OnNewChunk(fileId, 2, {'C', 'D', 'E', 'F'});

    EXPECT_EQ(collector.GetFile(fileId), nullptr);
}

//чанки пришли в обратном порядке
TEST(FileCollector, ChunksInReverseOrder)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    collector.CollectFile(fileId, 10);
    collector.OnNewChunk(fileId, 6, {'G', 'H', 'I', 'J'});
    collector.OnNewChunk(fileId, 2, {'C', 'D', 'E', 'F'});
    collector.OnNewChunk(fileId, 0, {'A', 'B'});

    const std::vector<uint8_t> expected{'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J'};
    ASSERT_NE(collector.GetFile(fileId), nullptr);
    EXPECT_EQ(*collector.GetFile(fileId), expected);
}

//повторно пришедший чанк не ломает сборку и не засчитывается дважды
TEST(FileCollector, DuplicateChunksAreIgnored)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    collector.CollectFile(fileId, 6);
    collector.OnNewChunk(fileId, 0, {'A', 'B', 'C'});
    collector.OnNewChunk(fileId, 0, {'A', 'B', 'C'});
    collector.OnNewChunk(fileId, 0, {'A', 'B', 'C'});

    //файл недособран, поэтому GetFile должен вернуть nullptr
    EXPECT_EQ(collector.GetFile(fileId), nullptr);

    collector.OnNewChunk(fileId, 3, {'D', 'E', 'F'});
    const std::vector<uint8_t> expected{'A', 'B', 'C', 'D', 'E', 'F'};
    ASSERT_NE(collector.GetFile(fileId), nullptr);
    EXPECT_EQ(*collector.GetFile(fileId), expected);
}

//чанк, полностью лежащий внутри уже полученного
TEST(FileCollector, ChunkInsideReceivedRange)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    collector.CollectFile(fileId, 6);
    collector.OnNewChunk(fileId, 0, {'A', 'B', 'C', 'D', 'E'});
    collector.OnNewChunk(fileId, 1, {'B', 'C'});
    EXPECT_EQ(collector.GetFile(fileId), nullptr);

    collector.OnNewChunk(fileId, 5, {'F'});
    const std::vector<uint8_t> expected{'A', 'B', 'C', 'D', 'E', 'F'};
    ASSERT_NE(collector.GetFile(fileId), nullptr);
    EXPECT_EQ(*collector.GetFile(fileId), expected);
}

//один чанк сразу на весь файл
TEST(FileCollector, SingleChunkWholeFile)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    collector.CollectFile(fileId, 4);
    collector.OnNewChunk(fileId, 0, {'A', 'B', 'C', 'D'});

    const std::vector<uint8_t> expected{'A', 'B', 'C', 'D'};
    ASSERT_NE(collector.GetFile(fileId), nullptr);
    EXPECT_EQ(*collector.GetFile(fileId), expected);
}

//чанк, выходящий за конец файла, игнорируется целиком
TEST(FileCollector, ChunkOutOfRangeIsIgnored)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    collector.CollectFile(fileId, 10);
    collector.OnNewChunk(fileId, 0, {'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H'});
    collector.OnNewChunk(fileId, 8, {'X', 'Y', 'Z', 'W'}); //позиции 8..11, а файл 0..9
    EXPECT_EQ(collector.GetFile(fileId), nullptr);

    //позиция ровно за концом файла
    collector.OnNewChunk(fileId, 10, {'X'});
    EXPECT_EQ(collector.GetFile(fileId), nullptr);

    collector.OnNewChunk(fileId, 8, {'I', 'J'});
    const std::vector<uint8_t> expected{'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J'};
    ASSERT_NE(collector.GetFile(fileId), nullptr);
    EXPECT_EQ(*collector.GetFile(fileId), expected);
}

//pos + chunk.size() переполняет size_t и не должен пройти проверку границ
TEST(FileCollector, ChunkWithHugePosIsIgnored)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    collector.CollectFile(fileId, 10);
    collector.OnNewChunk(fileId, SIZE_MAX, {'X', 'Y'});     //SIZE_MAX + 2 == 1
    collector.OnNewChunk(fileId, SIZE_MAX - 1, {'X', 'Y', 'Z'});

    EXPECT_EQ(collector.GetFile(fileId), nullptr);
}

//чанк для файла, о котором не сообщили через CollectFile
TEST(FileCollector, ChunkForUnknownFileIsIgnored)
{
    FileCollector collector;

    collector.OnNewChunk(42, 0, {'A', 'B', 'C'});

    EXPECT_EQ(collector.GetFile(42), nullptr);
}

//GetFile для неизвестного файла
TEST(FileCollector, GetFileForUnknownFileReturnsNull)
{
    FileCollector collector;

    EXPECT_EQ(collector.GetFile(7), nullptr);
}

//повторный CollectFile не сбрасывает уже полученные данные
TEST(FileCollector, RepeatedCollectFileKeepsData)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    collector.CollectFile(fileId, 4);
    collector.OnNewChunk(fileId, 0, {'A', 'B'});
    collector.CollectFile(fileId, 4);
    collector.OnNewChunk(fileId, 2, {'C', 'D'});

    const std::vector<uint8_t> expected{'A', 'B', 'C', 'D'};
    ASSERT_NE(collector.GetFile(fileId), nullptr);
    EXPECT_EQ(*collector.GetFile(fileId), expected);
}

//несколько файлов собираются независимо, чанки приходят вперемешку
TEST(FileCollector, SeveralFilesAreIndependent)
{
    FileCollector collector;

    collector.CollectFile(1, 4);
    collector.CollectFile(2, 3);

    collector.OnNewChunk(2, 1, {'y', 'z'});
    collector.OnNewChunk(1, 0, {'A', 'B'});
    collector.OnNewChunk(2, 0, {'x'});

    const std::vector<uint8_t> expected2{'x', 'y', 'z'};
    ASSERT_NE(collector.GetFile(2), nullptr);
    EXPECT_EQ(*collector.GetFile(2), expected2);
    EXPECT_EQ(collector.GetFile(1), nullptr);

    collector.OnNewChunk(1, 2, {'C', 'D'});
    const std::vector<uint8_t> expected1{'A', 'B', 'C', 'D'};
    ASSERT_NE(collector.GetFile(1), nullptr);
    EXPECT_EQ(*collector.GetFile(1), expected1);
}

//файл с произвольными байтами (не только буквы), побайтные чанки в перемешанном порядке
TEST(FileCollector, BinaryDataSingleByteChunksShuffled)
{
    FileCollector collector;
    const uint32_t fileId = 1;
    const size_t fileSize = 256;

    std::vector<uint8_t> expected(fileSize);
    for (size_t i = 0; i < fileSize; ++i)
    {
        expected[i] = static_cast<uint8_t>(i);
    }

    collector.CollectFile(fileId, fileSize);

    //шаг 7 взаимно прост с 256, поэтому обойдём все позиции ровно по одному разу
    for (size_t k = 0; k < fileSize; ++k)
    {
        const size_t pos = (k * 7) % fileSize;
        collector.OnNewChunk(fileId, pos, {expected[pos]});
    }

    ASSERT_NE(collector.GetFile(fileId), nullptr);
    EXPECT_EQ(*collector.GetFile(fileId), expected);
}

//файл нулевого размера сразу считается собранным: GetFile возвращает не nullptr, а пустой вектор
TEST(FileCollector, ZeroSizeFileIsComplete)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    collector.CollectFile(fileId, 0);

    ASSERT_NE(collector.GetFile(fileId), nullptr);
    EXPECT_TRUE(collector.GetFile(fileId)->empty());
}

//ReadFile отдаёт непрерывный готовый кусок с начала файла, пока остальное ещё не пришло
TEST(FileCollector, ReadFileReturnsReadyPrefix)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    collector.CollectFile(fileId, 10);
    collector.OnNewChunk(fileId, 0, {'A', 'B', 'C', 'D'});

    std::vector<uint8_t> buf(10);
    const size_t read = collector.ReadFile(fileId, 0, buf);

    ASSERT_EQ(read, 4u);
    EXPECT_EQ(std::vector<uint8_t>(buf.begin(), buf.begin() + read), std::vector<uint8_t>({'A', 'B', 'C', 'D'}));
}

//чтение останавливается на первом не пришедшем байте, куски после дыры не склеиваются
TEST(FileCollector, ReadFileStopsAtGap)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    collector.CollectFile(fileId, 10);
    collector.OnNewChunk(fileId, 0, {'A', 'B', 'C', 'D'});
    collector.OnNewChunk(fileId, 6, {'G', 'H', 'I', 'J'}); //позиции 4 и 5 ещё не пришли

    std::vector<uint8_t> buf(10);

    ASSERT_EQ(collector.ReadFile(fileId, 0, buf), 4u);
    EXPECT_EQ(std::vector<uint8_t>(buf.begin(), buf.begin() + 4), std::vector<uint8_t>({'A', 'B', 'C', 'D'}));

    //кусок после дыры читается, если начать прямо с него
    ASSERT_EQ(collector.ReadFile(fileId, 6, buf), 4u);
    EXPECT_EQ(std::vector<uint8_t>(buf.begin(), buf.begin() + 4), std::vector<uint8_t>({'G', 'H', 'I', 'J'}));
}

//чтение с середины готового куска
TEST(FileCollector, ReadFileFromMiddle)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    collector.CollectFile(fileId, 10);
    collector.OnNewChunk(fileId, 0, {'A', 'B', 'C', 'D'});

    std::vector<uint8_t> buf(10);

    ASSERT_EQ(collector.ReadFile(fileId, 2, buf), 2u);
    EXPECT_EQ(std::vector<uint8_t>(buf.begin(), buf.begin() + 2), std::vector<uint8_t>({'C', 'D'}));
}

//буфер меньше готового куска - читается ровно out.size() байт
TEST(FileCollector, ReadFileLimitedByBufferSize)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    collector.CollectFile(fileId, 10);
    collector.OnNewChunk(fileId, 0, {'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J'});

    std::vector<uint8_t> buf(3);

    ASSERT_EQ(collector.ReadFile(fileId, 5, buf), 3u);
    EXPECT_EQ(buf, std::vector<uint8_t>({'F', 'G', 'H'}));
}

//чтение маленьким буфером в цикле собирает весь файл
TEST(FileCollector, ReadFileInLoopReadsWholeFile)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    collector.CollectFile(fileId, 10);
    collector.OnNewChunk(fileId, 0, {'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J'});

    std::vector<uint8_t> result;
    std::vector<uint8_t> buf(3);
    size_t pos = 0;
    while (size_t read = collector.ReadFile(fileId, pos, buf))
    {
        result.insert(result.end(), buf.begin(), buf.begin() + read);
        pos += read;
    }

    EXPECT_EQ(result, std::vector<uint8_t>({'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J'}));
}

//байт на позиции pos ещё не пришёл - читать нечего
TEST(FileCollector, ReadFileFromMissingPosReturnsZero)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    collector.CollectFile(fileId, 10);
    collector.OnNewChunk(fileId, 0, {'A', 'B', 'C', 'D'});

    std::vector<uint8_t> buf(10);

    EXPECT_EQ(collector.ReadFile(fileId, 4, buf), 0u);
}

//pos за концом файла (в том числе огромный) - читать нечего, без выхода за границы
TEST(FileCollector, ReadFilePosOutOfRangeReturnsZero)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    collector.CollectFile(fileId, 4);
    collector.OnNewChunk(fileId, 0, {'A', 'B', 'C', 'D'});

    std::vector<uint8_t> buf(10);

    EXPECT_EQ(collector.ReadFile(fileId, 4, buf), 0u);
    EXPECT_EQ(collector.ReadFile(fileId, SIZE_MAX, buf), 0u);
}

//неизвестный файл и пустой буфер - читать нечего
TEST(FileCollector, ReadFileUnknownFileOrEmptyBufferReturnsZero)
{
    FileCollector collector;
    const uint32_t fileId = 1;

    std::vector<uint8_t> buf(10);
    EXPECT_EQ(collector.ReadFile(42, 0, buf), 0u);

    collector.CollectFile(fileId, 4);
    collector.OnNewChunk(fileId, 0, {'A', 'B', 'C', 'D'});

    std::vector<uint8_t> empty;
    EXPECT_EQ(collector.ReadFile(fileId, 0, empty), 0u);
}
