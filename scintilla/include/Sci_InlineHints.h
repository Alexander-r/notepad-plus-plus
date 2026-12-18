#ifndef SCI_INLINEHINTS_H
#define SCI_INLINEHINTS_H

#include "Sci_Position.h"

// Notepad++ Qt port: texts that are shown within the lines without being in the document, such as the names of parameters
// before the arguments. A view has its own, until another document is set. SCI_SETINLINEHINTS takes their number and an
// array of them in place of those before, and SCI_GETINLINEHINTS gives their number and fills an array of as many as
// wParam. They are in the style of SCI_SETINLINEHINTSTYLE.
struct Sci_InlineHint {
	Sci_Position position; // before which it is shown, where a line's first one cannot have one
	const char *text;
	int isAfterText; // whether it stays with the text before it, when something is put in between
};
#define SCI_SETINLINEHINTS 3990
#define SCI_GETINLINEHINTS 3991
#define SCI_SETINLINEHINTSTYLE 3992

#endif
