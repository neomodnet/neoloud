#if !defined(DARRAY_H)
#define DARRAY_H

class darray
{
protected:
	char *mData;
	int mUsed;
	int mAllocated;
	int mAllocChunk;
	bool mOutOfMemory;

public:
	darray();
	~darray();
	void clear();
	char *getDataInPos(int aPosition);
	// Does nothing once there isn't enough memory, see isOutOfMemory()
	void put(int aData);
	// Whether something is missing because there wasn't enough memory, since the last clear()
	bool isOutOfMemory() const { return mOutOfMemory; }
	void setOutOfMemory() { mOutOfMemory = true; }
	int getSize() const { return mUsed; }
	char *getData() { return mData; }
};

#endif
