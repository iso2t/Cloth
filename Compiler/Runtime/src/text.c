// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/expressions/Builtins.rst
// See Documentation/compiler/internals/Backend.rst

#include <cloth/array.h>
#include <cloth/float.h>
#include <cloth/format_spec.h>
#include <cloth/text.h>

#include <runtime.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <utf8proc.h>

#ifdef _WIN32
#	include <fcntl.h>
#	include <io.h>
#endif

struct TextStorage {
	ClothTextOwner owner;
	_Atomic size_t references;
	unsigned char  data[];
};

struct TextWriter {
	ClothTextOwner owner;
	size_t         capacity, used;
	_Atomic size_t references;
	unsigned char  data[];
};

static void referenceText (ClothTextOwner *owner, _Atomic size_t *references, int32_t change) {
	if (change > 0) {
		if (atomic_fetch_add_explicit(references, 1, memory_order_relaxed) == SIZE_MAX) clothRtError("too many references to text");
	} else if (atomic_fetch_sub_explicit(references, 1, memory_order_acq_rel) == 1) {
		free(owner);
	}
}

static void referenceStorage (ClothTextOwner *owner, int32_t change) {
	referenceText(owner, &((struct TextStorage *)owner)->references, change);
}

static void referenceWriter (ClothTextOwner *owner, int32_t change) {
	referenceText(owner, &((struct TextWriter *)owner)->references, change);
}

static const size_t maxTextLength = (size_t)PTRDIFF_MAX - sizeof(struct TextStorage);

static size_t textLength (size_t length, size_t extra) {
	if (length > maxTextLength || extra > maxTextLength - length) clothRtError("text exceeds addressable memory");
	return length + extra;
}

// A null destination measures the same pieces that the second pass writes.
static size_t writePart (unsigned char *data, size_t offset, ClothText part) {
	const size_t end = textLength(offset, part.length);
	if (data && part.length) memcpy(data + offset, part.data, part.length);
	return end;
}

// Only unpublished storage may grow. Once the bytes are shared, the
// owner and all views into them must keep their original addresses.
static struct TextStorage *reserveText (struct TextStorage *previous, size_t capacity) {
	if (capacity > maxTextLength) clothRtError("text exceeds addressable memory");
	const size_t        bytes   = sizeof(struct TextStorage) + capacity;
	struct TextStorage *storage = previous ? realloc(previous, bytes) : malloc(bytes);
	if (!storage) {
		free(previous);
		clothRtError("unable to allocate text");
	}
	return storage;
}

static ClothText ownText (struct TextStorage *storage, size_t length) {
	storage->owner.reference = referenceStorage;
	atomic_init(&storage->references, 1);
	return (ClothText){ .data = storage->data, .length = length, .owner = &storage->owner };
}

static unsigned char *allocateText (ClothText *out, const size_t length) {
	if (!length) {
		*out = (ClothText){ 0 };
		return NULL;
	}
	struct TextStorage *storage = reserveText(NULL, length);
	*out                        = ownText(storage, length);
	return storage->data;
}

static ClothText copyBytes (const unsigned char *data, const size_t length) {
	if (!length) return (ClothText){ 0 };
	ClothText out;
	memcpy(allocateText(&out, length), data, length);
	return out;
}

static size_t decode (const ClothText value, const size_t at, int32_t *scalar) {
	if (at >= value.length) return 0;
	const size_t           left   = value.length - at;
	const utf8proc_ssize_t length = utf8proc_iterate(value.data + at, left < 4 ? (utf8proc_ssize_t)left : 4, scalar);
	return length > 0 ? (size_t)length : 0;
}

static size_t advance (const ClothText value, const size_t at) {
	int32_t      scalar = 0;
	const size_t width  = decode(value, at, &scalar);
	if (!width) clothRtError("invalid string index");
	return at + width;
}

static ClothText slice (const ClothText value, const size_t begin, const size_t end) {
	return begin == end ? (ClothText){ 0 } : (ClothText){ .data = value.data + begin, .length = end - begin, .owner = value.owner };
}

static int matches (const ClothText value, const size_t at, const ClothText search) {
	return at <= value.length && search.length <= value.length - at && (!search.length || !memcmp(value.data + at, search.data, search.length));
}

static bool validUtf8 (ClothText value) {
	for (size_t at = 0; at < value.length;) {
		int32_t      scalar = 0;
		const size_t width  = decode(value, at, &scalar);
		if (!width) return false;
		at += width;
	}
	return true;
}

uint8_t clothRtDecodeUtf8 (ClothText *result, const ClothArray *bytes) {
	const ClothText value = { .data = bytes->data, .length = bytes->length };
	if (!validUtf8(value)) return 0;
	*result = copyBytes(value.data, value.length);
	return 1;
}

void clothRtTextJoin (ClothText *result, const ClothText *parts, const size_t count) {
	if (count > (size_t)PTRDIFF_MAX / sizeof(*parts)) clothRtArrayCapacityOverflow();
	size_t length = 0;
	for (size_t i = 0; i < count; ++i) length = textLength(length, parts[i].length);
	ClothText      text;
	unsigned char *data   = allocateText(&text, length);
	size_t         offset = 0;
	for (size_t i = 0; i < count; ++i) offset = writePart(data, offset, parts[i]);
	*result = text;
}

static void appendFormatPart (ClothArray *parts, ClothText part) {
	clothRtArrayAppend(parts, &part, sizeof(part), _Alignof(ClothText));
}

static ClothText formatLiteral (ClothText literal, size_t escapes) {
	if (!escapes) return clothTextRetain(literal);
	ClothText      text;
	unsigned char *next = allocateText(&text, literal.length - escapes);
	for (size_t i = 0; i < literal.length; ++i) {
		*next++ = literal.data[i];
		// Every percent in this validated literal starts a %% pair.
		if (literal.data[i] == '%') ++i;
	}
	return text;
}

void clothRtFormatParts (ClothArray *out, const ClothText *pattern, size_t count) {
	// Each field consumes at least two bytes and adds two descriptors.
	if (!out->length && count <= pattern->length / 2) clothRtArrayReserve(out, 2 * count + 1, sizeof(ClothText), _Alignof(ClothText));
	size_t start = 0, fields = 0, escapes = 0;
	for (size_t i = 0; i < pattern->length;) {
		if (pattern->data[i++] != '%') continue;
		const size_t    percent = i - 1;
		ClothFormatSpec spec;
		const char     *error = clothReadFormatSpec((const char *)pattern->data, pattern->length, &i, &spec);
		if (error) {
			char message[128];
			snprintf(message, sizeof(message), "format at byte %zu: %s", percent, error);
			clothRtError(message);
		}
		if (spec.conversion == '%') {
			++escapes;
			continue;
		}
		appendFormatPart(out, formatLiteral(slice(*pattern, start, percent), escapes));
		appendFormatPart(out, clothTextRetain(slice(*pattern, percent, i)));
		start   = i;
		escapes = 0;
		++fields;
	}
	if (fields != count) {
		char message[128];
		snprintf(message, sizeof(message), "format requires %zu argument%s, received %zu", fields, fields == 1 ? "" : "s", count);
		clothRtError(message);
	}
	appendFormatPart(out, formatLiteral(slice(*pattern, start, pattern->length), escapes));
}

void clothRtFormatTypeError (const ClothText *spec, size_t index, const ClothText *type) {
	fflush(stdout);
	fprintf(stderr, "Cloth runtime error: format argument %zu for ", index);
	fwrite(spec->data, 1, spec->length, stderr);
	fputs(" has type ", stderr);
	fwrite(type->data, 1, type->length, stderr);
	fputc('\n', stderr);
	exit(1);
}

static ClothFormatSpec fieldSpec (const ClothText *field) {
	if (!field->length || field->data[0] != '%') clothRtError("invalid format field");
	size_t          end = 1;
	ClothFormatSpec spec;
	const char     *error = clothReadFormatSpec((const char *)field->data, field->length, &end, &spec);
	if (error || end != field->length) clothRtError(error ? error : "invalid format field");
	return spec;
}

// Match utf8proc_encode_char, including its zero result for out-of-range input.
static size_t encodedWidth (int32_t scalar) {
	if ((uint32_t)scalar >= 0x110000) return 0;
	return scalar < 0x80 ? 1 : scalar < 0x800 ? 2 : scalar < 0x10000 ? 3 : 4;
}

static unsigned char *allocateEncoded (ClothText *out, size_t length) {
	// utf8proc requires four writable bytes even for the last one-byte scalar.
	unsigned char *data = allocateText(out, length ? textLength(length, 3) : 0);
	out->length         = length;
	return data;
}

void clothRtTextReserve (ClothText *out, size_t capacity) {
	if (!capacity) {
		*out = (ClothText){ 0 };
		return;
	}
	// As in allocateEncoded, leave room for a final utf8proc_encode_char.
	if (capacity > (size_t)PTRDIFF_MAX - sizeof(struct TextWriter) - 3) clothRtError("text exceeds addressable memory");
	struct TextWriter *writer = malloc(sizeof(*writer) + capacity + 3);
	if (!writer) clothRtError("unable to allocate text");
	writer->owner.reference = referenceWriter;
	atomic_init(&writer->references, 1);
	writer->capacity = capacity;
	writer->used     = 0;
	*out             = (ClothText){ .owner = &writer->owner };
}

static struct TextWriter *textWriter (const ClothText *target) {
	if (!target->owner && !target->length) return NULL;
	if (target->length || target->data || !target->owner || target->owner->reference != referenceWriter) clothRtError("invalid text writer");
	struct TextWriter *writer = (struct TextWriter *)target->owner;
	if (writer->used == SIZE_MAX) clothRtError("text writer already finished");
	return writer;
}

static unsigned char *writerSpan (const ClothText *target, size_t offset, size_t end) {
	struct TextWriter *writer = textWriter(target);
	if (!writer) return NULL;
	if (offset != writer->used || end > writer->capacity) clothRtError("invalid text write bounds");
	writer->used = end;
	return writer->data + offset;
}

size_t clothRtTextWriteScalar (const ClothText *target, size_t offset, int32_t scalar) {
	if (!utf8proc_codepoint_valid(scalar)) clothRtError("invalid Unicode scalar");
	const size_t   end  = textLength(offset, encodedWidth(scalar));
	unsigned char *data = writerSpan(target, offset, end);
	if (data) utf8proc_encode_char(scalar, data);
	return end;
}

size_t clothRtTextWritePart (const ClothText *target, size_t offset, const ClothText *part) {
	const size_t   end  = textLength(offset, part->length);
	unsigned char *data = writerSpan(target, offset, end);
	if (data && part->length) memcpy(data, part->data, part->length);
	return end;
}

void clothRtTextFinish (ClothText *out, const ClothText *target) {
	struct TextWriter *writer = textWriter(target);
	if (!writer) {
		*out = (ClothText){ 0 };
		return;
	}
	if (writer->used != writer->capacity) clothRtError("incomplete text writer");
	// All copies of the reservation must stop accepting writes at once.
	writer->used = SIZE_MAX;
	*out         = clothTextRetain((ClothText){ .data = writer->data, .length = writer->capacity, .owner = &writer->owner });
}

void clothRtFormatTextField (ClothText *out, const ClothText *field, const ClothText *value) {
	const ClothFormatSpec spec = fieldSpec(field);
	size_t                end = 0, scalars = 0;
	while (end < value->length && (spec.precision < 0 || scalars < (size_t)spec.precision)) {
		end = advance(*value, end);
		++scalars;
	}
	if (scalars >= (size_t)spec.width) {
		*out = clothTextRetain(slice(*value, 0, end));
		return;
	}
	const size_t         padding = (size_t)spec.width - scalars;
	const bool           left    = spec.flags & ClothLeft;
	const unsigned char *source  = value->data;
	unsigned char       *data    = allocateText(out, textLength(end, padding));
	memset(data + (left ? end : 0), ' ', padding);
	if (end) memcpy(data + (left ? 0 : padding), source, end);
}

void clothRtFormatCharField (ClothText *out, const ClothText *field, size_t index, const ClothText *type, int32_t scalar) {
	const ClothFormatSpec spec = fieldSpec(field);
	if (spec.conversion != 'c') clothRtFormatTypeError(field, index, type);
	const size_t width = encodedWidth(scalar);
	if (width && !utf8proc_codepoint_valid(scalar)) clothRtError("invalid string index");
	const size_t   scalars = width ? 1 : 0;
	const size_t   padding = (size_t)spec.width > scalars ? (size_t)spec.width - scalars : 0;
	const bool     left    = spec.flags & ClothLeft;
	unsigned char *data    = allocateEncoded(out, textLength(width, padding));
	if (width) utf8proc_encode_char(scalar, data + (left ? 0 : padding));
	if (padding) memset(data + (left ? width : 0), ' ', padding);
}

// Write the sign, base prefix and padding once. The caller fills the digit span.
static unsigned char *reserveIntegerText (ClothText *out, ClothFormatSpec field, bool negative, bool zero, size_t n) {
	const char    c     = field.conversion;
	size_t        zeros = field.precision > 0 && (size_t)field.precision > n ? (size_t)field.precision - n : 0;
	unsigned char prefix[3];
	size_t        prefixSize = 0;
	if (negative)
		prefix[prefixSize++] = '-';
	else if (field.flags & ClothPlus)
		prefix[prefixSize++] = '+';
	else if (field.flags & ClothSpace)
		prefix[prefixSize++] = ' ';
	if (field.flags & ClothAlternate) {
		if (c == 'o' && !zeros && (!n || !zero)) prefix[prefixSize++] = '0';
		if (!zero && (c == 'b' || c == 'x' || c == 'X')) {
			prefix[prefixSize++] = '0';
			prefix[prefixSize++] = (unsigned char)c;
		}
	}
	const size_t used   = prefixSize + zeros + n;
	const size_t length = (size_t)field.width > used ? (size_t)field.width : used;
	if (!length) {
		*out = (ClothText){ 0 };
		return NULL;
	}
	size_t spaces = length - used;
	if ((field.flags & ClothZero) && !(field.flags & ClothLeft) && field.precision < 0) {
		zeros += spaces;
		spaces = 0;
	}
	unsigned char *data = allocateText(out, length);
	const size_t   left = field.flags & ClothLeft ? 0 : spaces;
	if (spaces) memset(data + (left ? 0 : used), ' ', spaces);
	if (prefixSize) memcpy(data + left, prefix, prefixSize);
	if (zeros) memset(data + left + prefixSize, '0', zeros);
	return data + left + prefixSize + zeros;
}

void clothRtFormatFloatField (ClothText *out, const ClothText *field, size_t index, const ClothText *type, double value) {
	const ClothFormatSpec spec = fieldSpec(field);
	if (!clothFormatFloat(spec.conversion)) clothRtFormatTypeError(field, index, type);
	char   format[12] = "%";
	size_t at         = 1;
	if (spec.flags & ClothAlternate) format[at++] = '#';
	if (spec.flags & ClothZero) format[at++] = '0';
	if (spec.flags & ClothPlus) format[at++] = '+';
	if (spec.flags & ClothSpace) format[at++] = ' ';
	format[at++]    = '*';
	format[at++]    = '.';
	format[at++]    = '*';
	format[at]      = spec.conversion;
	const int width = (spec.flags & ClothLeft) ? -spec.width : spec.width;
	char      local[128];
	const int length = snprintf(local, sizeof(local), format, width, spec.precision, value);
	if (length < 0) clothRtError("formatted float exceeds addressable text");
	if ((size_t)length < sizeof(local)) {
		*out = copyBytes((const unsigned char *)local, (size_t)length);
		return;
	}
	char *buffer = (char *)allocateText(out, (size_t)length + 1);
	if (snprintf(buffer, (size_t)length + 1, format, width, spec.precision, value) != length) clothRtError("unable to format float");
	out->length = (size_t)length;
}

struct FloatOutput {
	ClothText      *out;
	ClothFormatSpec spec;
	bool            upper;
	unsigned char  *expanded;
};

static char *reserveDecimalText (void *context, size_t capacity) {
	struct FloatOutput *output = context;
	// Fixed fields add fractional digits to the integer. Scientific fields
	// use the same digits on both sides of the point. Allow for the exponent.
	size_t precision = (size_t)output->spec.precision;
	size_t size      = capacity + 2;
	if (output->spec.conversion == 'f')
		size += precision;
	else {
		if (precision + 3 > size && (output->spec.conversion == 'e' || (output->spec.flags & ClothAlternate))) size = precision + 3;
		size += 32;
	}
	if (size < (size_t)output->spec.width) size = (size_t)output->spec.width;
	output->expanded = allocateText(output->out, size);
	return (char *)output->expanded;
}

// The digits are still live here. Fill the final string directly, including
// all field padding, before the conversion's stack buffers go out of scope.
static void writeDecimal (void *context, ClothFloatDigits x) {
	struct FloatOutput *output     = context;
	ClothFormatSpec     spec       = output->spec;
	bool                upper      = output->upper;
	char                style      = spec.conversion;
	char                sign       = x.negative ? '-' : spec.flags & ClothPlus ? '+' : spec.flags & ClothSpace ? ' ' : 0;
	int64_t             limit      = !style ? x.fixedLimit : spec.precision ? spec.precision : 1;
	bool                scientific = style == 'e' || (style != 'f' && (x.order < -4 || x.order >= limit));
	int64_t             point      = scientific ? 1 : x.order + 1;
	int64_t             digits     = (int64_t)strlen(x.digits);
	int64_t             fraction   = style == 'e' || style == 'f' ? spec.precision : ((spec.flags & ClothAlternate) ? limit : digits) - point;
	if (fraction < 0) fraction = 0;
	bool    dot = fraction || (spec.flags & ClothAlternate);
	char    exponent[32];
	int     suffix = scientific ? snprintf(exponent, sizeof exponent, "%c%+03lld", upper ? 'E' : 'e', (long long)x.order) : 0;
	int64_t length = (sign != 0) + (x.special ? 3 : (point > 0 ? point : 1) + dot + fraction + suffix);
	if (length > INT_MAX) clothRtError("formatted float exceeds addressable text");
	size_t         pad   = spec.width > length ? (size_t)(spec.width - length) : 0;
	bool           zeros = !x.special && (spec.flags & ClothZero) && !(spec.flags & ClothLeft);
	size_t         size  = (size_t)length + pad;
	unsigned char *data  = output->expanded;
	if (data) {
		if (size > output->out->length) clothRtError("formatted float exceeds addressable text");
		output->out->length = size;
	} else
		data = allocateText(output->out, size);
	size_t         left  = spec.flags & ClothLeft ? 0 : pad;
	unsigned char *bytes = data + left + (sign != 0);
	if (x.special) {
		for (int i = 0; i < 3; ++i) bytes[i] = (unsigned char)(x.digits[i] - (upper ? 'a' - 'A' : 0));
	} else {
		int64_t whole   = point > 0 ? point : 0;
		int64_t prefix  = whole < digits ? whole : digits;
		int64_t leading = point < 0 ? -point : 0;
		if (leading > fraction) leading = fraction;
		int64_t count = digits - prefix;
		if (count > fraction - leading) count = fraction - leading;
		unsigned char *pointAt = bytes + (whole ? whole : 1);
		unsigned char *frac    = pointAt + dot;
		// For an expanded integer x.digits starts at data. Move both
		// pieces rightward, last one first, before inserting any padding.
		if (count) memmove(frac + leading, x.digits + prefix, (size_t)count);
		if (prefix) memmove(bytes, x.digits, (size_t)prefix);
		memset(bytes + prefix, '0', whole ? (size_t)(whole - prefix) : 1);
		if (dot) *pointAt = '.';
		memset(frac, '0', (size_t)leading);
		memset(frac + leading + count, '0', (size_t)(fraction - leading - count));
		if (suffix) memcpy(frac + fraction, exponent, (size_t)suffix);
	}
	if (sign) data[zeros ? 0 : left] = (unsigned char)sign;
	if (zeros)
		memset(data + (sign != 0), '0', pad);
	else
		memset(data + (left ? 0 : length), ' ', pad);
}

// Passing no field selects the normal ::str conversion.
void clothRtTextFloatBits (ClothText *out, const ClothText *field, size_t index, const ClothText *type, const void *bits, uint32_t width) {
	struct FloatOutput output = { .out = out };
	if (field) {
		output.spec = fieldSpec(field);
		if (!clothFormatFloat(output.spec.conversion)) clothRtFormatTypeError(field, index, type);
		if (output.spec.precision < 0) output.spec.precision = 6;
	}
	output.upper = output.spec.conversion >= 'A' && output.spec.conversion <= 'Z';
	if (output.upper) output.spec.conversion += 'a' - 'A';
	clothFloatWriteDecimal(bits, width, output.spec.conversion, output.spec.precision, (ClothFloatWriter){ writeDecimal, reserveDecimalText }, &output);
}

static void writeText (FILE *stream, const ClothText *value, const uint8_t newline) {
	if ((value->length && fwrite(value->data, 1, value->length, stream) != value->length) || (newline && fputc('\n', stream) == EOF) || fflush(stream) == EOF)
		clothRtError(stream == stderr ? "standard error write failed" : "standard output write failed");
}

void clothRtTextWrite (const ClothText *value, const uint8_t newline) {
	writeText(stdout, value, newline);
}

void clothRtTextWriteError (const ClothText *value) {
	writeText(stderr, value, 0);
}

static uint8_t readLine (ClothText *result) {
	struct TextStorage *storage = NULL;
	size_t              length = 0, capacity = 0;
	int                 c = fgetc(stdin);
	while (c != EOF && c != '\n') {
		const unsigned char byte = (unsigned char)c;
		c                        = fgetc(stdin);
		if (byte == '\r' && c == '\n') break;
		if (length == capacity) {
			if (length == maxTextLength) clothRtError("text exceeds addressable memory");
			capacity = !capacity ? 64 : capacity > maxTextLength / 2 ? maxTextLength : 2 * capacity;
			storage  = reserveText(storage, capacity);
		}
		storage->data[length++] = byte;
	}
	ClothText line = length ? ownText(storage, length) : (ClothText){ 0 };
	if ((c == EOF && !length) || ferror(stdin) || !validUtf8(line)) {
		clothTextRelease(&line);
		return 0;
	}
	*result = line;
	return 1;
}

uint8_t clothRtTextInput (ClothText *result, const ClothText *prompt) {
	clothRtTextWrite(prompt, 0);
#ifdef _WIN32
	const int fd = _fileno(stdin);
	if (fd < 0) return 0;
	if (!_isatty(fd)) {
		// Text-mode reads consume Ctrl-Z as EOF. Hold the stream lock across the mode change and buffered read.
		_lock_file(stdin);
		const int mode  = _setmode(fd, _O_BINARY);
		uint8_t   valid = 0;
		if (mode != -1) {
			valid = readLine(result);
			if (mode != _O_BINARY && _setmode(fd, mode) == -1 && valid) {
				clothTextRelease(result);
				valid = 0;
			}
		}
		_unlock_file(stdin);
		return valid;
	}
#endif
	return readLine(result);
}

// The quotient shrinks at the front while completed digits grow from the
// back. For radices below 256 the remaining quotient never needs more
// bytes than it has digits, so the two regions cannot overlap.
static size_t decimalDigits (unsigned char *scratch, size_t pos, size_t used) {
	// Long division needs room for the remainder and the next input byte.
#if defined(__SIZEOF_INT128__) && !defined(CLOTH_FORCE_DECIMAL_FALLBACK)
	typedef __uint128_t Wide;
	typedef uint64_t    Chunk;
	const Chunk         base        = UINT64_C(10000000000000000000);
	const unsigned      chunkDigits = 19;
#else
	typedef uint64_t Wide;
	typedef uint32_t Chunk;
	const Chunk      base        = UINT32_C(1000000000);
	const unsigned   chunkDigits = 9;
#endif
	while (used > sizeof(Chunk)) {
		Chunk rem = 0;
		for (size_t i = used; i; --i) {
			const Wide current = ((Wide)rem << 8) | scratch[i - 1];
			scratch[i - 1]     = (unsigned char)(current / base);
			rem                = (Chunk)(current % base);
		}
		while (used && !scratch[used - 1]) --used;
		// Every chunk below the leading one needs its full width, even a zero chunk.
		for (unsigned i = 0; i < chunkDigits; ++i) {
			scratch[--pos] = (unsigned char)('0' + rem % 10);
			rem /= 10;
		}
	}

	Chunk top = 0;
	while (used) top = (top << 8) | scratch[--used];
	do {
		scratch[--pos] = (unsigned char)('0' + top % 10);
		top /= 10;
	} while (top);
	return pos;
}

static size_t radixDigits (unsigned char *scratch, size_t pos, size_t used, unsigned radix) {
	do {
		unsigned rem = 0;
		for (size_t i = used; i; --i) {
			const unsigned current = (rem << 8) | scratch[i - 1];
			scratch[i - 1]         = (unsigned char)(current / radix);
			rem                    = current % radix;
		}
		while (used && !scratch[used - 1]) --used;
		scratch[--pos] = (unsigned char)"0123456789abcdefghijklmnopqrstuvwxyz"[rem];
	} while (used);
	return pos;
}

static void formatInteger (ClothText *out, const unsigned char *bits, uint32_t width, bool isSigned, unsigned radix, ClothFormatSpec field) {
	if (!width || width > 65536) clothRtError("invalid numeric width");
	// Each digit carries at least floor(log2(radix)) bits. Powers of two
	// need only the magnitude because their exact digit count is known.
	unsigned group = 1;
	while ((2u << group) <= radix) ++group;
	const bool    powerOfTwo = radix == (1u << group);
	const size_t  bytes      = (width + 7) / 8;
	const size_t  capacity   = powerOfTwo ? bytes : (width + group - 1) / group;
	unsigned char scratch[capacity];
	const bool    negative = isSigned && (bits[bytes - 1] & (1u << ((width - 1) % 8)));
	unsigned      carry    = negative;
	for (size_t i = 0; i < bytes; ++i) {
		const unsigned byte = (negative ? bits[i] ^ 255u : bits[i]) + carry;
		scratch[i]          = (unsigned char)byte;
		carry               = byte >> 8;
	}
	if (width % 8) scratch[bytes - 1] &= (1u << (width % 8)) - 1;
	size_t used = bytes;
	while (used && !scratch[used - 1]) --used;
	if (!used) {
		const size_t   n      = field.precision != 0;
		unsigned char *digits = reserveIntegerText(out, field, false, true, n);
		if (n) *digits = '0';
		return;
	}
	if (powerOfTwo) {
		size_t significant = (used - 1) * 8;
		for (unsigned top = scratch[used - 1]; top; top >>= 1) ++significant;
		const size_t   n        = (significant + group - 1) / group;
		unsigned char *digits   = reserveIntegerText(out, field, negative, false, n);
		const char    *alphabet = field.conversion == 'X' ? "0123456789ABCDEF" : "0123456789abcdefghijklmnopqrstuvwxyz";
		for (size_t i = 0; i < n; ++i) {
			const size_t bit  = i * group;
			const size_t byte = bit / 8;
			unsigned     pair = scratch[byte];
			if (byte + 1 < used) pair |= (unsigned)scratch[byte + 1] << 8;
			digits[n - i - 1] = (unsigned char)alphabet[(pair >> (bit % 8)) & (radix - 1)];
		}
		return;
	}
	const size_t pos = radix == 10 ? decimalDigits(scratch, capacity, used) : radixDigits(scratch, capacity, used, radix);
	const size_t n   = capacity - pos;
	memcpy(reserveIntegerText(out, field, negative, false, n), scratch + pos, n);
}

void clothRtTextInteger (ClothText *out, const unsigned char *bits, const uint32_t width, const uint8_t isSigned, const int32_t radix) {
	if (radix < 2 || radix > 36) clothRtError("integer radix must be between 2 and 36");
	formatInteger(out, bits, width, isSigned, (unsigned)radix, (ClothFormatSpec){ .precision = -1 });
}

void clothRtFormatIntegerField (ClothText *out, const ClothText *spec, size_t index, const ClothText *type, const unsigned char *bits, uint32_t width,
                                uint8_t isSigned) {
	const ClothFormatSpec field = fieldSpec(spec);
	const char            c     = field.conversion;
	if (!clothFormatInteger(c) || (c == 'u' && isSigned)) clothRtFormatTypeError(spec, index, type);
	const unsigned radix = c == 'b' ? 2 : c == 'o' ? 8 : c == 'x' || c == 'X' ? 16 : 10;
	formatInteger(out, bits, width, isSigned, radix, field);
}

void clothRtTextFloat (ClothText *out, const double value, const int32_t width) {
	char         buffer[32];
	const size_t size = clothRtFormatFloat(buffer, value, width);
	*out              = copyBytes((const unsigned char *)buffer, size);
}

void clothRtTextChar (ClothText *out, const int32_t scalar) {
	unsigned char *data = allocateEncoded(out, encodedWidth(scalar));
	if (data) utf8proc_encode_char(scalar, data);
}

uint8_t clothRtCharTest (const int32_t scalar, const int32_t test) {
	const utf8proc_category_t category = utf8proc_category(scalar);
	const int                 letter   = category >= UTF8PROC_CATEGORY_LU && category <= UTF8PROC_CATEGORY_LO;
	switch (test) {
		case ClothWhitespace:
			return (scalar >= 9 && scalar <= 13) || scalar == 0x85 || (category >= UTF8PROC_CATEGORY_ZS && category <= UTF8PROC_CATEGORY_ZP);
		case ClothLetter:
			return letter;
		case ClothDigit:
			return category == UTF8PROC_CATEGORY_ND;
		case ClothLetterOrDigit:
			return letter || category == UTF8PROC_CATEGORY_ND;
		case ClothUpper:
			return utf8proc_isupper(scalar);
		case ClothLower:
			return utf8proc_islower(scalar);
		default:
			clothRtError("unknown character query");
	}
}

int32_t clothRtCharCase (const int32_t value, const uint8_t upper) {
	return upper ? utf8proc_toupper(value) : utf8proc_tolower(value);
}

void clothRtTextFromChars (ClothText *out, const int32_t *scalars, const size_t count) {
	if (count > (size_t)PTRDIFF_MAX / sizeof(*scalars)) clothRtArrayCapacityOverflow();
	size_t length = 0;
	for (size_t i = 0; i < count; ++i) length = textLength(length, encodedWidth(scalars[i]));
	unsigned char *next = allocateEncoded(out, length);
	for (size_t i = 0; i < count; ++i) {
		if (encodedWidth(scalars[i])) next += utf8proc_encode_char(scalars[i], next);
	}
}

static size_t mapCase (ClothText value, uint8_t upper, unsigned char *data) {
	size_t length = 0;
	for (size_t i = 0; i < value.length;) {
		int32_t      scalar = 0;
		const size_t width  = decode(value, i, &scalar);
		if (!width) clothRtError("invalid string index");
		i += width;
		scalar = clothRtCharCase(scalar, upper);
		if (data)
			length += (size_t)utf8proc_encode_char(scalar, data + length);
		else
			length = textLength(length, encodedWidth(scalar));
	}
	return length;
}

void clothRtTextCase (ClothText *out, const ClothText *value, const uint8_t upper) {
	const ClothText text   = *value;
	const size_t    length = mapCase(text, upper, NULL);
	unsigned char  *data   = allocateEncoded(out, length);
	if (data) mapCase(text, upper, data);
}

static size_t advanceBy (const ClothText value, size_t at, size_t count) {
	while (count--) at = advance(value, at);
	return at;
}

struct TextCursor {
	ClothText text;
	size_t    nextIndex;
	size_t    nextByte;
};
static _Thread_local struct TextCursor cursor;
static _Thread_local uint8_t           indexingEnabled;

uint8_t clothRtSetTextIndexing (const uint8_t enabled) {
	const uint8_t previous = indexingEnabled;
	indexingEnabled        = enabled;
	if (!enabled) clothTextRelease(&cursor.text);
	return previous;
}

static size_t byteOffset (const ClothText value, const size_t index) {
	if (indexingEnabled && cursor.text.data == value.data && cursor.text.length == value.length && cursor.nextIndex <= index)
		return advanceBy(value, cursor.nextByte, index - cursor.nextIndex);
	return advanceBy(value, 0, index);
}

int32_t clothRtTextAt (const ClothText *value, const size_t index) {
	const size_t at     = byteOffset(*value, index);
	int32_t      scalar = 0;
	const size_t width  = decode(*value, at, &scalar);
	if (!width) clothRtError("string index out of bounds");
	if (indexingEnabled) {
		// Pin the cached bytes so allocator address reuse cannot turn an old offset into a hit.
		if (cursor.text.owner != value->owner) {
			clothTextRetain(*value);
			clothTextRelease(&cursor.text);
		}
		cursor = (struct TextCursor){ .text = *value, .nextIndex = index + 1, .nextByte = at + width };
	}
	return scalar;
}

void clothRtTextSubstring (ClothText *out, const ClothText *value, const size_t start, const size_t end) {
	if (end < start) clothRtError("invalid substring bounds");
	const size_t first = byteOffset(*value, start);
	*out               = clothTextRetain(slice(*value, first, advanceBy(*value, first, end - start)));
}

size_t clothRtTextFind (const ClothText *value, const ClothText *search, const uint8_t last) {
	size_t found = SIZE_MAX;
	for (size_t i = 0, index = 0;; ++index) {
		if (matches(*value, i, *search)) {
			found = index;
			if (!last) break;
		}
		if (i == value->length) break;
		i = advance(*value, i);
	}
	return found;
}

uint8_t clothRtTextMatches (const ClothText *value, const ClothText *search, const int32_t end) {
	if (end == ClothBoth) return value->length == search->length && matches(*value, 0, *search);
	return search->length <= value->length && matches(*value, end == ClothStart ? 0 : value->length - search->length, *search);
}

void clothRtTextAffix (ClothText *out, const ClothText *value, const ClothText *search, const int32_t end) {
	*out = clothTextRetain(!clothRtTextMatches(value, search, end) ? *value :
	                       end == ClothStart                       ? slice(*value, search->length, value->length) :
	                                                                 slice(*value, 0, value->length - search->length));
}

void clothRtTextTrim (ClothText *out, const ClothText *value, const int32_t ends) {
	if (!ends) {
		*out = clothTextRetain(*value);
		return;
	}
	size_t first = value->length, last = 0;
	for (size_t i = 0; i < value->length;) {
		int32_t      scalar = 0;
		const size_t start  = i;
		i += decode(*value, i, &scalar);
		if (!clothRtCharTest(scalar, ClothWhitespace)) {
			if (first == value->length) first = start;
			last = i;
		}
	}
	if (first == value->length) {
		*out = (ClothText){ 0 };
		return;
	}
	*out = clothTextRetain(slice(*value, ends & ClothStart ? first : 0, ends & ClothEnd ? last : value->length));
}

void clothRtTextChars (ClothArray *out, const ClothText *value) {
	// Each non-continuation byte starts one scalar, including embedded NUL.
	if (!out->length && out->capacity < value->length) {
		size_t count = 0;
		for (size_t i = 0; i < value->length; ++i) count += (value->data[i] & 0xc0) != 0x80;
		clothRtArrayReserve(out, count, sizeof(int32_t), _Alignof(int32_t));
	}
	for (size_t i = 0; i < value->length;) {
		int32_t      scalar = 0;
		const size_t width  = decode(*value, i, &scalar);
		if (!width) clothRtError("invalid string index");
		i += width;
		clothRtArrayAppend(out, &scalar, sizeof(scalar), _Alignof(int32_t));
	}
}

void clothRtTextSplit (ClothArray *out, const ClothText *value, const ClothText *separator) {
	size_t start = 0;
	for (size_t i = 0;;) {
		if (matches(*value, i, *separator)) {
			const ClothText part = clothTextRetain(slice(*value, start, i));
			clothRtArrayAppend(out, &part, sizeof(part), _Alignof(ClothText));
			start = i + separator->length;
			if (separator->length) {
				i = start;
				continue;
			}
		}
		if (i == value->length) break;
		i = advance(*value, i);
	}
	const ClothText part = clothTextRetain(slice(*value, start, value->length));
	clothRtArrayAppend(out, &part, sizeof(part), _Alignof(ClothText));
}

// Measure and emit with the same traversal. Empty searches also match
// after the last scalar, and a replacement is never searched again.
static size_t replaceText (unsigned char *data, ClothText value, ClothText search, ClothText replacement, uint8_t first) {
	size_t length = 0, start = 0;
	bool   matched = false;
	for (size_t i = 0;;) {
		if (matches(value, i, search)) {
			matched = true;
			length  = writePart(data, length, slice(value, start, i));
			length  = writePart(data, length, replacement);
			start   = i + search.length;
			if (first) break;
			if (search.length) {
				i = start;
				continue;
			}
		}
		if (i == value.length) break;
		i = advance(value, i);
	}
	if (!matched) return SIZE_MAX;
	return writePart(data, length, slice(value, start, value.length));
}

void clothRtTextReplace (ClothText *out, const ClothText *value, const ClothText *search, const ClothText *replacement, const uint8_t first) {
	const size_t length = replaceText(NULL, *value, *search, *replacement, first);
	if (length == SIZE_MAX) {
		*out = clothTextRetain(*value);
		return;
	}
	ClothText      text;
	unsigned char *data = allocateText(&text, length);
	if (data) replaceText(data, *value, *search, *replacement, first);
	*out = text;
}
