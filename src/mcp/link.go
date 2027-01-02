package main

import (
	"bufio"
	"bytes"
	"context"
	"encoding/json"
	"fmt"
	"maps"
	"net"
	"os"
	"path/filepath"
	"slices"
	"strconv"
	"strings"
	"sync"
	"time"

	"github.com/modelcontextprotocol/go-sdk/mcp"
)

const (
	connectTimeout = 2 * time.Second
	startTimeout   = 30 * time.Second
	startPoll      = 200 * time.Millisecond

	refusedText = `The user has not let AI programs in. Ask them to choose what you may do in its settings, on the page "AI". If Muxora has only just started, try again in a few seconds.`
	closedText  = "Muxora was closed, or the user has stopped letting AI programs in."
)

type linkState int

const (
	stateConnected linkState = iota
	stateRefuses
	stateNotRunning
)

type connKey struct {
	name   string
	remote string
}

type appLink struct {
	runCtx           context.Context
	stateDir         string
	explicitStateDir string
	fixedPipe        string
	terminal         string

	mu       sync.Mutex
	closing  bool // takes no more calls
	inFlight sync.WaitGroup
	conns    map[connKey]*pipeConn
}

func newAppLink(runCtx context.Context, stateDir, explicitStateDir, fixedPipe, terminal string) *appLink {
	return &appLink{
		runCtx:           runCtx,
		stateDir:         stateDir,
		explicitStateDir: explicitStateDir,
		fixedPipe:        fixedPipe,
		terminal:         terminal,
		conns:            make(map[connKey]*pipeConn),
	}
}

// takeNoMore lets calls go on that have begun, and refuses others.
func (l *appLink) takeNoMore() {
	l.mu.Lock()
	l.closing = true
	l.mu.Unlock()
}

// close ends the calls that have begun too: for Muxora they end with the pipe.
func (l *appLink) close() {
	l.mu.Lock()
	l.closing = true
	conns := slices.Collect(maps.Values(l.conns))
	l.mu.Unlock()
	for _, c := range conns {
		c.close()
	}
	l.inFlight.Wait()
}

func (l *appLink) call(ctx context.Context, tool string, args json.RawMessage, name, remote string) (*mcp.CallToolResult, error) {
	l.mu.Lock()
	if l.closing {
		l.mu.Unlock()
		return textResult(closedText, true), nil
	}
	l.inFlight.Add(1)
	l.mu.Unlock()
	defer l.inFlight.Done()

	callCtx, cancel := context.WithCancel(ctx)
	stopAfter := context.AfterFunc(l.runCtx, cancel)
	defer func() {
		stopAfter()
		cancel()
	}()

	if l.fixedPipe != "" && tool == "app_start" {
		return textResult("Muxora is running.", false), nil
	}

	var key connKey
	if l.fixedPipe != "" {
		key = connKey{name: name, remote: remote}
	}
	client := name
	if remote != "" {
		if name == "" {
			client = "(" + remote + ")"
		} else {
			client = name + " (" + remote + ")"
		}
	}

	conn, state := l.reach(callCtx, key)
	if callCtx.Err() != nil {
		return nil, callCtx.Err()
	}
	if l.fixedPipe != "" && conn == nil {
		return textResult(closedText, true), nil
	}
	if tool == "app_start" && state == stateNotRunning {
		return l.startMuxora(callCtx)
	}
	if state == stateNotRunning {
		return textResult("Muxora is not running. app_start opens it.", true), nil
	}
	if state == stateRefuses {
		return textResult("Muxora is running. "+refusedText, true), nil
	}
	if tool == "app_start" {
		return textResult("Muxora is running.", false), nil
	}
	return conn.call(callCtx, callMessage{Tool: tool, Arguments: args, Client: client, Terminal: l.terminal, Network: l.fixedPipe != ""})
}

func (l *appLink) reach(ctx context.Context, key connKey) (*pipeConn, linkState) {
	l.mu.Lock()
	defer l.mu.Unlock()
	if c := l.conns[key]; c != nil && !c.hasEnded() {
		return c, stateConnected
	}

	pipe := l.fixedPipe
	var pid int64
	if pipe == "" {
		var ok bool
		pid, ok = readLockPID(l.stateDir)
		if !ok {
			return nil, stateNotRunning
		}
		pipe = fmt.Sprintf("muxora-ai-%d", pid)
	}

	dialCtx, cancel := context.WithTimeout(ctx, connectTimeout)
	raw, err := dialPipe(dialCtx, pipe)
	cancel()
	if err != nil {
		if l.fixedPipe == "" && pipeExists(fmt.Sprintf("muxora-%d", pid)) {
			return nil, stateRefuses
		}
		return nil, stateNotRunning
	}

	pc := newPipeConn(raw, func(ended *pipeConn) { l.drop(key, ended) })
	l.conns[key] = pc
	return pc, stateConnected
}

func (l *appLink) drop(key connKey, target *pipeConn) {
	l.mu.Lock()
	if l.conns[key] == target {
		delete(l.conns, key)
	}
	l.mu.Unlock()
}

func (l *appLink) startMuxora(ctx context.Context) (*mcp.CallToolResult, error) {
	exe, err := os.Executable()
	if err != nil {
		return textResult("Muxora could not be started: "+err.Error(), true), nil
	}
	var args []string
	if l.explicitStateDir != "" {
		args = []string{"--state-dir", l.explicitStateDir}
	}
	if err := startDesktop(muxoraExecutable(filepath.Dir(exe)), args); err != nil {
		return textResult("Muxora could not be started: "+err.Error(), true), nil
	}

	deadline := time.Now().Add(startTimeout)
	ticker := time.NewTicker(startPoll)
	defer ticker.Stop()
	for {
		select {
		case <-ctx.Done():
			return nil, ctx.Err()
		case <-ticker.C:
		}
		_, state := l.reach(ctx, connKey{})
		if state == stateConnected {
			return textResult("Muxora was started.", false), nil
		}
		if time.Now().After(deadline) {
			if state == stateRefuses {
				return textResult("Muxora was started. "+refusedText, true), nil
			}
			return textResult("Muxora was started, but does not run. Ask the user to start it.", true), nil
		}
	}
}

func readLockPID(stateDir string) (int64, bool) {
	data, err := os.ReadFile(filepath.Join(stateDir, "running.lock"))
	if err != nil {
		return 0, false
	}
	line, _, _ := strings.Cut(string(data), "\n")
	pid, err := strconv.ParseInt(strings.TrimSpace(line), 10, 64)
	return pid, err == nil && pid > 0
}

func textResult(text string, isError bool) *mcp.CallToolResult {
	return &mcp.CallToolResult{
		Content: []mcp.Content{&mcp.TextContent{Text: text}},
		IsError: isError,
	}
}

// pipeConn is a connection to Muxora. One goroutine writes and one reads, so
// that a call can always be given up, also while Muxora does not read.
type pipeConn struct {
	conn  net.Conn
	out   chan any
	ended chan struct{} // closed when nothing more comes

	mu      sync.Mutex
	nextID  int64
	waiting map[int64]chan *mcp.CallToolResult
}

func newPipeConn(conn net.Conn, onEnd func(*pipeConn)) *pipeConn {
	p := &pipeConn{
		conn:    conn,
		out:     make(chan any),
		ended:   make(chan struct{}),
		waiting: make(map[int64]chan *mcp.CallToolResult),
	}
	go p.writeLoop()
	go func() {
		p.readLoop()
		p.close()
		close(p.ended)
		onEnd(p)
	}()
	return p
}

func (p *pipeConn) hasEnded() bool {
	select {
	case <-p.ended:
		return true
	default:
		return false
	}
}

// close ends both loops, and with them what waits.
func (p *pipeConn) close() { _ = p.conn.Close() }

type callMessage struct {
	ID        int64           `json:"id"`
	Tool      string          `json:"tool"`
	Arguments json.RawMessage `json:"arguments"`
	Client    string          `json:"client"`
	Terminal  string          `json:"terminal"`
	Network   bool            `json:"network"` // Others of this name at this address come through it too.
}

type cancelMessage struct {
	Cancel int64 `json:"cancel"`
}

// A call is never sent again by itself: Muxora may have done it already.
func (p *pipeConn) call(ctx context.Context, message callMessage) (*mcp.CallToolResult, error) {
	if trimmed := bytes.TrimSpace(message.Arguments); len(trimmed) == 0 || bytes.Equal(trimmed, []byte("null")) {
		message.Arguments = json.RawMessage("{}")
	}
	result := make(chan *mcp.CallToolResult, 1)
	p.mu.Lock()
	p.nextID++
	id := p.nextID
	message.ID = id
	p.waiting[id] = result
	p.mu.Unlock()
	defer func() {
		p.mu.Lock()
		delete(p.waiting, id)
		p.mu.Unlock()
	}()

	select {
	case p.out <- message:
	case <-p.ended:
		return textResult(closedText, true), nil
	case <-ctx.Done():
		return nil, ctx.Err()
	}
	select {
	case res := <-result:
		return res, nil
	case <-p.ended:
		select {
		case res := <-result: // the last one that came
			return res, nil
		default:
			return textResult(closedText, true), nil
		}
	case <-ctx.Done():
		go func() {
			select {
			case p.out <- cancelMessage{id}:
			case <-p.ended:
			}
		}()
		return nil, ctx.Err()
	}
}

func (p *pipeConn) writeLoop() {
	encoder := json.NewEncoder(p.conn) // ends each with a new line
	for {
		select {
		case message := <-p.out:
			if encoder.Encode(message) != nil {
				p.close()
				return
			}
		case <-p.ended:
			return
		}
	}
}

func (p *pipeConn) readLoop() {
	reader := bufio.NewReader(p.conn)
	for {
		line, err := reader.ReadBytes('\n')
		if err != nil {
			return
		}
		var header struct {
			ID int64 `json:"id"`
		}
		var res mcp.CallToolResult
		if json.Unmarshal(line, &header) != nil || json.Unmarshal(line, &res) != nil {
			continue
		}
		p.mu.Lock()
		result := p.waiting[header.ID]
		delete(p.waiting, header.ID)
		p.mu.Unlock()
		if result != nil {
			result <- &res
		}
	}
}
