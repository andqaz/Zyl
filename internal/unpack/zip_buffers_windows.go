// Управляет памятью нативного Deflate в пределах одного ZIP. Одно выделение
// содержит вход и результат, который остаётся занятым до закрытия читателя.
package unpack

import (
	"bytes"
	"sync"
	"zyl/internal/workload"
)

type zipBuffers struct {
	mu                           sync.Mutex
	remaining                    int
	bufferedFiles, largestBuffer int
	idle                         [][]byte
}

func newZIPBuffers() *zipBuffers {
	return &zipBuffers{remaining: workload.InflateBudget()}
}

// take подбирает ближайший размер. При нехватке памяти работник сразу
// переходит на потоковое чтение, не ожидая освобождения других читателей.
func (p *zipBuffers) take(size int) []byte {
	size = roundedBufferSize(size)
	p.mu.Lock()
	best := -1
	for i, b := range p.idle {
		if len(b) >= size && (best < 0 || len(b) < len(p.idle[best])) {
			best = i
		}
	}
	if best >= 0 {
		buf := p.remove(best)
		p.mu.Unlock()
		return buf
	}
	for p.remaining < size && len(p.idle) > 0 {
		p.remaining += len(p.remove(len(p.idle) - 1))
	}
	if p.remaining < size {
		p.mu.Unlock()
		return nil
	}
	p.remaining -= size
	p.mu.Unlock()
	return make([]byte, size)
}

func (p *zipBuffers) remove(i int) []byte {
	b := p.idle[i]
	last := len(p.idle) - 1
	p.idle[i] = p.idle[last]
	p.idle[last] = nil
	p.idle = p.idle[:last]
	return b
}

func (p *zipBuffers) put(b []byte) {
	p.mu.Lock()
	p.idle = append(p.idle, b)
	p.mu.Unlock()
}

type inflatedBlock struct {
	*bytes.Reader
	pool   *zipBuffers
	buffer []byte
}

// Close возвращает блок после записи и исключает повторное использование через читатель.
func (b *inflatedBlock) Close() error {
	if b.buffer != nil {
		b.Reset(nil)
		b.pool.put(b.buffer)
		b.buffer = nil
	}
	return nil
}

// Небольшие различия в сжатом размере не требуют нового выделения на каждый файл.
func roundedBufferSize(size int) int {
	const page = 64 << 10
	return (size + page - 1) &^ (page - 1)
}

// writeLimit вызывается после планирования до запуска работников.
// Один крупный файл среди тысяч мелких не должен замедлять весь архив.
func (p *zipBuffers) writeLimit(entries int) int {
	if p.largestBuffer == 0 || p.bufferedFiles < (entries+3)/4 {
		return 0
	}
	return max(1, p.remaining/roundedBufferSize(p.largestBuffer))
}
