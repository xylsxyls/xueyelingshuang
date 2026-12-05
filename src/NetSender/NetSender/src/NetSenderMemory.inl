inline bool NetSenderMemory::overlaps(const void* left, size_t leftSize, const void* right, size_t rightSize)
{
    if (left == nullptr || right == nullptr || leftSize == 0 || rightSize == 0)
    {
        return false;
    }
    const uintptr_t a = reinterpret_cast<uintptr_t>(left);
    const uintptr_t b = reinterpret_cast<uintptr_t>(right);
    return a >= b ? a - b < rightSize : b - a < leftSize;
}