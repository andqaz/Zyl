// Отбирает блоки для пробного быстрого Deflate в нативном ZIP-кодировщике.
// Проверяет распределение байтов в каждой части, не меняя метод ZIP.
package fastzip

import "encoding/binary"

// uniformBytes отбрасывает неоднородные блоки до пробного сжатия.
func uniformBytes(data []byte) bool {
	const window = 64 << 10
	const mean = window / 256
	// Для независимых байтов ожидаемая сумма квадратов отклонений
	// близка к размеру окна. Запас допускает статистические колебания.
	const limit = window * 3 / 2
	for len(data) >= window {
		var counts [256]int32
		for _, value := range data[:window] {
			counts[value]++
		}
		var variance int64
		for _, n := range counts {
			diff := int64(n) - mean
			variance += diff * diff
		}
		if variance > limit {
			return false
		}
		data = data[window:]
	}
	return len(data) == 0
}

// sparseMatches оценивает повторяемость троек в равномерном блоке 1 МиБ.
// Одной гистограммы недостаточно, например для периодических данных.
func sparseMatches(data []byte) bool {
	const hashBits = 14
	const multiplier uint32 = 0x9e3779b1
	// На случайном блоке таблица из 16К позиций даёт около 1024
	// совпадений трёх байтов и четырёх совпадений четырёх байтов.
	const maxTriples, maxQuads = 1400, 16
	var recent [1 << hashBits]uint32
	triples, quads := 0, 0
	for i := 1; i+4 <= len(data); i++ {
		word := binary.LittleEndian.Uint32(data[i:])
		slot := ((word << 8) * multiplier) >> (32 - hashBits)
		prev := int(recent[slot])
		recent[slot] = uint32(i)
		diff := word ^ binary.LittleEndian.Uint32(data[prev:])
		if diff&0xffffff != 0 {
			continue
		}
		triples++
		if triples > maxTriples {
			return false
		}
		if diff == 0 {
			quads++
			if quads > maxQuads || (i+6 <= len(data) && binary.LittleEndian.Uint16(data[i+4:]) == binary.LittleEndian.Uint16(data[prev+4:])) {
				return false
			}
		}
	}
	return true
}

// storedSegment записывает выровненные блоки Deflate без сжатия.
// BFINAL остаётся нулевым, поток завершает общий код записи файла.
func storedSegment(data []byte) []byte {
	const maxLen = 1<<16 - 1
	const headerSize = 5
	blocks := (len(data) + maxLen - 1) / maxLen
	out := make([]byte, 0, len(data)+headerSize*blocks)
	for len(data) > 0 {
		n := min(len(data), maxLen)
		out = append(out, 0)
		out = binary.LittleEndian.AppendUint16(out, uint16(n))
		out = binary.LittleEndian.AppendUint16(out, ^uint16(n))
		out = append(out, data[:n]...)
		data = data[n:]
	}
	return out
}
