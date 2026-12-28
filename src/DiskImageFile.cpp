////////////////////////////////////////////////////////////
// DiskImage File
//
// Written by Manuke

////////////////////////////////////////////////////////////
// include

#include "StdHeader.h"

#include "DiskImageFile.h"

////////////////////////////////////////////////////////////
// implementation of CDiskImageFile

////////////////////////////////////////////////////////////
// attribute

// file open callback function

CDiskImageFile::DiskImageFileOpenCallback
	CDiskImageFile::m_pDiskImageFileOpenCallback = NULL;

// file close callback function

CDiskImageFile::DiskImageFileCloseCallback
	CDiskImageFile::m_pDiskImageFileCloseCallback = NULL;

// file expand callback function

CDiskImageFile::DiskImageFileExpandCallback
	CDiskImageFile::m_pDiskImageFileExpandCallback = NULL;

////////////////////////////////////////////////////////////
// create & destroy

// default constructor

CDiskImageFile::CDiskImageFile() :
	m_nFileID(-1), m_nDiskIDSerial(0),
	m_bReadOnly(false),
	m_pbtData(NULL), m_dwSize(0)
{
}

// constructor(file id specified)

CDiskImageFile::CDiskImageFile(int nFileID) :
	m_nFileID(nFileID), m_nDiskIDSerial(0),
	m_bReadOnly(false),
	m_pbtData(NULL), m_dwSize(0)
{
}

// copy constructor

CDiskImageFile::CDiskImageFile(const CDiskImageFile& difOther) :
	m_nFileID(difOther.m_nFileID),
	m_nDiskIDSerial(difOther.m_nDiskIDSerial),
	m_fstrFileName(difOther.m_fstrFileName),
	m_bReadOnly(difOther.m_bReadOnly),
	m_pbtData(difOther.m_pbtData), m_dwSize(difOther.m_dwSize),
	m_listDiskImage(difOther.m_listDiskImage)
{
}

// destructor

CDiskImageFile::~CDiskImageFile() {
	clear();
}

// load disk image

int CDiskImageFile::Load(
	const std::string& fstrFileName, bool bReadOnly)
{
	m_bReadOnly = bReadOnly;
	int nResult = m_pDiskImageFileOpenCallback(
		fstrFileName, m_bReadOnly, m_pbtData, m_dwSize);
	if (nResult == ERR_NOERROR) {
		uint8_t* pbtData = m_pbtData;
		uint32_t dwLeft = m_dwSize;
		do {
			m_listDiskImage.push_back(m_nFileID);
			iterator itImage = end();
			itImage--;
			uint32_t dwImageSize = (*itImage).SetDiskImagePtr(pbtData, dwLeft);
			if (dwImageSize > 0) {
				(*itImage).SetDiskID(m_nDiskIDSerial++);
				dwLeft -= dwImageSize;
				pbtData += dwImageSize;
			} else {
				erase(itImage);
				dwLeft = 0;
			}
		} while (dwLeft > 0);
		if (size() <= 0) {
			clear();
			nResult = ERR_BADSTRUCTURE;
		} else {
			m_fstrFileName = fstrFileName;
		}
	}
	return nResult;
}

////////////////////////////////////////////////////////////
// operation

// get index of disk image
//
//     pDiskImage
//         disk image
//     retrun
//         index in images
//         (-1 : not contained)

int CDiskImageFile::GetDiskImageIndex(CDiskImage* pDiskImage) {
	if (GetFileID() != pDiskImage->GetFileID()) {
		return -1;
	}
	int nIndex = 0;
	iterator itImage;
	for (itImage = begin(); itImage != end(); itImage++) {
		if (((*itImage).GetFileID() == pDiskImage->GetFileID()) &&
			((*itImage).GetDiskID() == pDiskImage->GetDiskID()))
		{
			break;
		} else {
			nIndex++;
		}
	}
	if (itImage == end()) {
		nIndex = -1;
	}
	return nIndex;
}

// expand track of disk image
//
//     The area is inserted into the file, so the following tracks and disk
//     images move. The buffer may move too.
//
//     pDiskImage
//         disk image
//     nTrack
//         track number
//     dwTrackSize
//         required track size
//     return
//         true if the track has the required size

bool CDiskImageFile::ExpandTrack(
	CDiskImage* pDiskImage, int nTrack, uint32_t dwTrackSize)
{
	if ((GetDiskImageIndex(pDiskImage) < 0) ||
		(nTrack < 0) || (nTrack >= pDiskImage->GetTrackCount()))
	{
		return false;
	}
	uint32_t dwOldTrackSize = pDiskImage->GetTrackSize(nTrack);
	if (dwOldTrackSize >= dwTrackSize) {
		return true;
	}
	if (m_pDiskImageFileExpandCallback == NULL) {
		return false;
	}
	uint32_t dwExpandSize = dwTrackSize-dwOldTrackSize;
	uint32_t dwInsertOfs =
		(uint32_t)(pDiskImage->GetDiskImagePtr()-m_pbtData)+
		pDiskImage->GetTrackEndOffset(nTrack);
	uint32_t dwOldSize = m_dwSize;
	uint8_t* pbtData = m_pbtData;
	if (m_pDiskImageFileExpandCallback(pbtData, dwOldSize+dwExpandSize) !=
			ERR_NOERROR)
	{
		return false;
	}
	m_pbtData = pbtData;
	m_dwSize = dwOldSize+dwExpandSize;
	memmove(
		m_pbtData+dwInsertOfs+dwExpandSize,
		m_pbtData+dwInsertOfs,
		dwOldSize-dwInsertOfs);
	memset(m_pbtData+dwInsertOfs, 0x00, dwExpandSize);
	uint8_t* pbtImage = m_pbtData;
	uint32_t dwLeft = m_dwSize;
	for (iterator itImage = begin(); itImage != end(); itImage++) {
		if (&(*itImage) == pDiskImage) {
			// The header is in front of the inserted area.
			pDiskImage->RebaseDiskImagePtr(pbtImage);
			pDiskImage->ExpandTrackHeader(nTrack, dwExpandSize);
		}
		uint32_t dwImageSize = (*itImage).SetDiskImagePtr(pbtImage, dwLeft);
		pbtImage += dwImageSize;
		dwLeft -= dwImageSize;
	}
	return pDiskImage->GetTrackSize(nTrack) >= dwTrackSize;
}
