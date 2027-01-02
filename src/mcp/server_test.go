package main

import (
	"bufio"
	"bytes"
	"context"
	"crypto/rand"
	"encoding/json"
	"errors"
	"io"
	"net"
	"net/http"
	"os"
	"os/exec"
	"strings"
	"sync"
	"sync/atomic"
	"testing"
	"time"

	"github.com/modelcontextprotocol/go-sdk/mcp"
)

func TestMain(m *testing.M) {
	if len(os.Args) > 1 {
		switch os.Args[1] {
		case "-run-main":
			os.Exit(run(os.Args[2:], os.Stdin, os.Stdout, os.Stderr))
		case "-desktop-starter", "-desktop-child":
			os.Exit(runDesktopHelper(os.Args[1], os.Args[2:]))
		}
	}
	os.Exit(m.Run())
}

// next waits for what has to come, and says what did not.
func next[T any](t *testing.T, from <-chan T, what string) T {
	t.Helper()
	select {
	case one := <-from:
		return one
	case <-time.After(20 * time.Second):
		t.Fatalf("%s did not come", what)
		panic("unreachable")
	}
}

type fakePipeCall struct {
	ConnID    int64
	ID        int64           `json:"id"`
	Tool      string          `json:"tool"`
	Arguments json.RawMessage `json:"arguments"`
	Client    string          `json:"client"`
	Terminal  string          `json:"terminal"`
	reply     func(content any, isError bool)
	closeConn func()
}

type fakePipeCancel struct {
	ConnID int64
	Cancel int64 `json:"cancel"`
}

type fakeMuxora struct {
	name    string
	calls   chan fakePipeCall
	cancels chan fakePipeCancel
	ended   chan int64 // connections
	conns   atomic.Int64
}

func startFakeMuxora(t *testing.T) *fakeMuxora {
	t.Helper()
	name := "muxora-test-ai-" + rand.Text()
	ln := listenPipe(t, name)
	t.Cleanup(func() { _ = ln.Close() })

	f := &fakeMuxora{
		name:    name,
		calls:   make(chan fakePipeCall, 32),
		cancels: make(chan fakePipeCancel, 32),
		ended:   make(chan int64, 32),
	}
	go func() {
		for {
			conn, err := ln.Accept()
			if err != nil {
				return
			}
			connID := f.conns.Add(1)
			go f.serveConn(connID, conn)
		}
	}()
	return f
}

func (f *fakeMuxora) serveConn(connID int64, conn net.Conn) {
	defer func() {
		_ = conn.Close()
		f.ended <- connID
	}()
	var writeMu sync.Mutex
	reader := bufio.NewReader(conn)
	for {
		line, err := reader.ReadBytes('\n')
		line = bytes.TrimSpace(line)
		if len(line) > 0 {
			var probe struct {
				Cancel *int64 `json:"cancel"`
			}
			if json.Unmarshal(line, &probe) == nil && probe.Cancel != nil {
				f.cancels <- fakePipeCancel{ConnID: connID, Cancel: *probe.Cancel}
			} else {
				var call fakePipeCall
				if json.Unmarshal(line, &call) == nil {
					call.ConnID = connID
					call.reply = func(content any, isError bool) {
						writeMu.Lock()
						defer writeMu.Unlock()
						data, _ := json.Marshal(map[string]any{
							"id":      call.ID,
							"content": content,
							"isError": isError,
						})
						_, _ = conn.Write(append(data, '\n'))
					}
					call.closeConn = func() { _ = conn.Close() }
					f.calls <- call
				}
			}
		}
		if err != nil {
			return
		}
	}
}

type runningHTTP struct {
	addr       string
	secret     string
	closeStdin func()
	wait       func() (int, string, string)
}

func startHTTPProcess(t *testing.T, addr, pipeName, secret string) *runningHTTP {
	t.Helper()
	exe, err := os.Executable()
	if err != nil {
		t.Fatal(err)
	}
	cmd := exec.Command(exe, "-run-main", "--http", addr, "--pipe", pipeName)
	stdinR, stdinW, err := os.Pipe()
	if err != nil {
		t.Fatal(err)
	}
	stdoutR, stdoutW, err := os.Pipe()
	if err != nil {
		t.Fatal(err)
	}
	var stderrBuf bytes.Buffer
	cmd.Stdin = stdinR
	cmd.Stdout = stdoutW
	cmd.Stderr = &stderrBuf

	if err := cmd.Start(); err != nil {
		t.Fatal(err)
	}
	_ = stdinR.Close()
	_ = stdoutW.Close()

	if _, err := io.WriteString(stdinW, secret+"\n"); err != nil {
		t.Fatal(err)
	}

	var stdoutRest bytes.Buffer
	// What it says first, or its end, has to come.
	hangs := time.AfterFunc(20*time.Second, func() { _ = cmd.Process.Kill() })
	defer hangs.Stop()
	stdoutReader := bufio.NewReader(stdoutR)
	firstLine, lineErr := stdoutReader.ReadString('\n')

	doneCh := make(chan int, 1)
	go func() {
		_, _ = io.Copy(&stdoutRest, stdoutReader)
		_ = stdoutR.Close()
		err := cmd.Wait()
		code := 0
		if err != nil {
			var exitErr *exec.ExitError
			if errors.As(err, &exitErr) {
				code = exitErr.ExitCode()
			} else {
				code = -1
			}
		}
		doneCh <- code
	}()

	var closeOnce sync.Once
	closeStdin := func() {
		closeOnce.Do(func() { _ = stdinW.Close() })
	}
	var waitCode int
	var waitOut, waitErr string
	var waitOnce sync.Once
	waitFn := func() (int, string, string) {
		waitOnce.Do(func() {
			hangs := time.AfterFunc(20*time.Second, func() { _ = cmd.Process.Kill() })
			waitCode = <-doneCh
			hangs.Stop()
			waitOut = firstLine + stdoutRest.String()
			waitErr = stderrBuf.String()
		})
		return waitCode, waitOut, waitErr
	}
	t.Cleanup(func() {
		closeStdin()
		waitFn()
	})

	var listening struct {
		Listening string `json:"listening"`
	}
	if lineErr == nil {
		_ = json.Unmarshal([]byte(firstLine), &listening)
	}
	return &runningHTTP{
		addr:       listening.Listening,
		secret:     secret,
		closeStdin: closeStdin,
		wait:       waitFn,
	}
}

type bearerRoundTripper struct {
	token string
}

func (b bearerRoundTripper) RoundTrip(req *http.Request) (*http.Response, error) {
	clone := req.Clone(req.Context())
	if b.token != "" {
		clone.Header.Set("Authorization", "Bearer "+b.token)
	}
	return http.DefaultTransport.RoundTrip(clone)
}

func connectClient(t *testing.T, ctx context.Context, addr, secret string, impl *mcp.Implementation, opts *mcp.ClientSessionOptions) *mcp.ClientSession {
	t.Helper()
	client := mcp.NewClient(impl, nil)
	session, err := client.Connect(ctx, &mcp.StreamableClientTransport{
		Endpoint:   "http://" + addr + "/mcp",
		HTTPClient: &http.Client{Transport: bearerRoundTripper{token: secret}},
	}, opts)
	if err != nil {
		t.Fatalf("Connect failed: %v", err)
	}
	t.Cleanup(func() { _ = session.Close() })
	return session
}

func TestHTTPListsAndCallsTools(t *testing.T) {
	fake := startFakeMuxora(t)
	srv := startHTTPProcess(t, "127.0.0.1:0", fake.name, "top-secret-key-9182")
	if srv.addr == "" {
		_, out, errOut := srv.wait()
		t.Fatalf("server did not report listening address; stdout=%q stderr=%q", out, errOut)
	}

	ctx := context.Background()
	session := connectClient(t, ctx, srv.addr, srv.secret, &mcp.Implementation{
		Name:    "claude-code",
		Title:   "Claude Code",
		Version: "1.0",
	}, nil)

	listed, err := session.ListTools(ctx, nil)
	if err != nil {
		t.Fatalf("ListTools: %v", err)
	}
	if len(listed.Tools) == 0 {
		t.Fatal("ListTools returned no tools")
	}

	// app_start over HTTP answers directly without touching the pipe.
	startRes, err := session.CallTool(ctx, &mcp.CallToolParams{Name: "app_start"})
	if err != nil {
		t.Fatalf("CallTool app_start: %v", err)
	}
	if startRes.IsError || len(startRes.Content) != 1 || startRes.Content[0].(*mcp.TextContent).Text != "Muxora is running." {
		t.Fatalf("unexpected app_start result: %+v", startRes)
	}

	// Regular tool call passes arguments verbatim and returns text + image content.
	pngBytes := []byte{0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'}
	received := make(chan fakePipeCall, 1)
	go func() {
		call := <-fake.calls
		received <- call
		call.reply([]map[string]any{
			{"type": "text", "text": `{"ok":true}`},
			{"type": "image", "mimeType": "image/png", "data": pngBytes},
		}, false)
	}()

	res, err := session.CallTool(ctx, &mcp.CallToolParams{
		Name:      "terminal_read",
		Arguments: map[string]any{"target": "a1b2c3d4", "rows": 10},
	})
	if err != nil {
		t.Fatalf("CallTool terminal_read: %v", err)
	}
	if call := next(t, received, "the call"); call.Tool != "terminal_read" || string(call.Arguments) != `{"rows":10,"target":"a1b2c3d4"}` {
		t.Fatalf("received %s(%s)", call.Tool, call.Arguments)
	}
	if res.IsError || len(res.Content) != 2 {
		t.Fatalf("unexpected result: %+v", res)
	}
	if got := res.Content[0].(*mcp.TextContent).Text; got != `{"ok":true}` {
		t.Fatalf("text content = %q", got)
	}
	img := res.Content[1].(*mcp.ImageContent)
	if img.MIMEType != "image/png" || !bytes.Equal(img.Data, pngBytes) {
		t.Fatalf("image content = (%q, %x)", img.MIMEType, img.Data)
	}
}

func TestHTTPRejectsMissingOrWrongSecretAndUnknownPath(t *testing.T) {
	fake := startFakeMuxora(t)
	const secret = "correct-secret-4821"
	srv := startHTTPProcess(t, "127.0.0.1:0", fake.name, secret)

	post := func(path, authHeader string) int {
		t.Helper()
		req, err := http.NewRequest(http.MethodPost, "http://"+srv.addr+path, strings.NewReader(`{"jsonrpc":"2.0","id":1,"method":"ping"}`))
		if err != nil {
			t.Fatal(err)
		}
		req.Header.Set("Content-Type", "application/json")
		req.Header.Set("Accept", "application/json, text/event-stream")
		if authHeader != "" {
			req.Header.Set("Authorization", authHeader)
		}
		resp, err := http.DefaultClient.Do(req)
		if err != nil {
			t.Fatal(err)
		}
		_ = resp.Body.Close()
		return resp.StatusCode
	}

	if got := post("/mcp", ""); got != http.StatusUnauthorized {
		t.Fatalf("missing secret: status = %d, want 401", got)
	}
	if got := post("/mcp", "Bearer wrong-secret"); got != http.StatusUnauthorized {
		t.Fatalf("wrong secret: status = %d, want 401", got)
	}
	if got := post("/mcp?token="+secret, ""); got != http.StatusUnauthorized {
		t.Fatalf("secret in query: status = %d, want 401", got)
	}
	if got := post("/other", "Bearer "+secret); got != http.StatusNotFound {
		t.Fatalf("other path: status = %d, want 404", got)
	}
}

func TestHTTPRejectsCrossOriginRequest(t *testing.T) {
	fake := startFakeMuxora(t)
	const secret = "origin-secret-7721"
	srv := startHTTPProcess(t, "127.0.0.1:0", fake.name, secret)

	req, err := http.NewRequest(http.MethodPost, "http://"+srv.addr+"/mcp", strings.NewReader(`{"jsonrpc":"2.0","id":1,"method":"ping"}`))
	if err != nil {
		t.Fatal(err)
	}
	req.Header.Set("Content-Type", "application/json")
	req.Header.Set("Accept", "application/json, text/event-stream")
	req.Header.Set("Authorization", "Bearer "+secret)
	req.Header.Set("Origin", "https://evil.example")

	resp, err := http.DefaultClient.Do(req)
	if err != nil {
		t.Fatal(err)
	}
	_ = resp.Body.Close()
	if resp.StatusCode != http.StatusForbidden {
		t.Fatalf("cross-origin status = %d, want 403", resp.StatusCode)
	}
}

func TestHTTPSeparatesPipeConnectionsByClientName(t *testing.T) {
	fake := startFakeMuxora(t)
	srv := startHTTPProcess(t, "127.0.0.1:0", fake.name, "pipe-pool-secret")
	ctx := context.Background()

	alpha1 := connectClient(t, ctx, srv.addr, srv.secret, &mcp.Implementation{Name: "alpha", Version: "1"}, nil)
	alpha2 := connectClient(t, ctx, srv.addr, srv.secret, &mcp.Implementation{Name: "other-id", Title: "alpha", Version: "1"}, nil)
	beta := connectClient(t, ctx, srv.addr, srv.secret, &mcp.Implementation{Name: "beta", Version: "1"}, nil)

	callAndRecord := func(s *mcp.ClientSession) fakePipeCall {
		t.Helper()
		var recorded fakePipeCall
		done := make(chan struct{})
		go func() {
			recorded = <-fake.calls
			recorded.reply([]map[string]any{{"type": "text", "text": "ok"}}, false)
			close(done)
		}()
		if _, err := s.CallTool(ctx, &mcp.CallToolParams{Name: "state_read"}); err != nil {
			t.Fatalf("CallTool: %v", err)
		}
		next(t, done, "the call")
		return recorded
	}

	c1 := callAndRecord(alpha1)
	c2 := callAndRecord(alpha2)
	c3 := callAndRecord(beta)

	if c1.Client != "alpha" || c2.Client != "alpha" || c3.Client != "beta" {
		t.Fatalf("clients = (%q, %q, %q), want (alpha, alpha, beta)", c1.Client, c2.Client, c3.Client)
	}
	if c1.ConnID != c2.ConnID {
		t.Fatalf("same-named clients used different pipe connections (%d vs %d)", c1.ConnID, c2.ConnID)
	}
	if c1.ConnID == c3.ConnID {
		t.Fatalf("differently named clients shared pipe connection %d", c1.ConnID)
	}

	// If a pipe connection drops, the next call reconnects cleanly.
	c2.closeConn()
	connected := make(chan int64, 1)
	go func() {
		call := <-fake.calls
		connected <- call.ConnID
		call.reply([]map[string]any{{"type": "text", "text": "reconnected"}}, false)
	}()
	// The first call after close either observes the disconnect or already reconnects;
	// a subsequent call must succeed on a new pipe connection.
	res, err := alpha1.CallTool(ctx, &mcp.CallToolParams{Name: "state_read"})
	if err != nil {
		t.Fatalf("CallTool after disconnect: %v", err)
	}
	if res.IsError {
		res, err = alpha1.CallTool(ctx, &mcp.CallToolParams{Name: "state_read"})
		if err != nil {
			t.Fatalf("second CallTool after disconnect: %v", err)
		}
	}
	if res.IsError {
		t.Fatalf("no new pipe connection after disconnect: %+v", res)
	}
	if id := next(t, connected, "the connection"); id == c1.ConnID {
		t.Fatalf("pipe connection %d is still used after disconnect", id)
	}
}

func TestHTTPCancelsInFlightCallsOnNewAndLegacyProtocols(t *testing.T) {
	for _, tc := range []struct {
		name    string
		opts    *mcp.ClientSessionOptions
		wantVer string
	}{
		{name: "new-2026-07-28", opts: nil, wantVer: "2026-07-28"},
		{name: "legacy-2025-11-25", opts: &mcp.ClientSessionOptions{ProtocolVersion: "2025-11-25"}, wantVer: "2025-11-25"},
	} {
		t.Run(tc.name, func(t *testing.T) {
			fake := startFakeMuxora(t)
			srv := startHTTPProcess(t, "127.0.0.1:0", fake.name, "cancel-secret")
			ctx := context.Background()

			session := connectClient(t, ctx, srv.addr, srv.secret, &mcp.Implementation{Name: "canceller", Version: "1"}, tc.opts)
			if got := session.InitializeResult().ProtocolVersion; got != tc.wantVer {
				t.Fatalf("negotiated protocol = %q, want %q", got, tc.wantVer)
			}

			callCtx, cancel := context.WithCancel(ctx)
			callDone := make(chan error, 1)
			go func() {
				_, err := session.CallTool(callCtx, &mcp.CallToolParams{Name: "terminal_wait"})
				callDone <- err
			}()

			received := next(t, fake.calls, "the call")
			cancel()

			cancelled := next(t, fake.cancels, "the cancellation")
			if cancelled.Cancel != received.ID {
				t.Fatalf("cancelled ID = %d, want %d", cancelled.Cancel, received.ID)
			}
			if err := next(t, callDone, "the end of the call"); err == nil {
				t.Fatal("expected cancelled CallTool to return an error")
			}
		})
	}
}

func TestHTTPExitsWithErrorWhenPortInUse(t *testing.T) {
	occupied, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer occupied.Close()

	const secret = "never-print-this-secret-port-busy"
	srv := startHTTPProcess(t, occupied.Addr().String(), "muxora-unused", secret)
	code, out, errOut := srv.wait()
	if code != 1 {
		t.Fatalf("exit code = %d, want 1 (stdout=%q stderr=%q)", code, out, errOut)
	}
	if strings.TrimSpace(errOut) == "" {
		t.Fatal("expected failure reason on stderr")
	}
	if strings.Contains(out, secret) || strings.Contains(errOut, secret) {
		t.Fatalf("secret leaked into output: stdout=%q stderr=%q", out, errOut)
	}
}

func TestHTTPExitsWhenStdinClosesAndEndsCallsWithoutLeakingSecret(t *testing.T) {
	fake := startFakeMuxora(t)
	const secret = "never-print-this-secret-live-session"
	srv := startHTTPProcess(t, "127.0.0.1:0", fake.name, secret)

	ctx := context.Background()
	session := connectClient(t, ctx, srv.addr, secret, &mcp.Implementation{Name: "watcher", Version: "1"}, &mcp.ClientSessionOptions{
		ProtocolVersion: "2025-11-25",
	})

	go func() {
		_, _ = session.CallTool(ctx, &mcp.CallToolParams{Name: "terminal_wait"})
	}()
	inFlight := next(t, fake.calls, "the call")

	srv.closeStdin()

	if id := next(t, fake.ended, "the end of the connection"); id != inFlight.ConnID {
		t.Fatalf("connection %d ended, want %d", id, inFlight.ConnID)
	}
	code, out, errOut := srv.wait()
	if code != 0 {
		t.Fatalf("exit code = %d, want 0 (stderr=%q)", code, errOut)
	}
	if strings.Contains(out, secret) || strings.Contains(errOut, secret) {
		t.Fatalf("secret leaked into output: stdout=%q stderr=%q", out, errOut)
	}
}

// As when an AI program changes the port that it is connected through.
func TestHTTPStillAnswersWhatEndedIt(t *testing.T) {
	fake := startFakeMuxora(t)
	srv := startHTTPProcess(t, "127.0.0.1:0", fake.name, "last-answer-secret")
	ctx := context.Background()
	session := connectClient(t, ctx, srv.addr, srv.secret, &mcp.Implementation{Name: "changer", Version: "1"}, nil)

	type outcome struct {
		res *mcp.CallToolResult
		err error
	}
	done := make(chan outcome, 1)
	go func() {
		res, err := session.CallTool(ctx, &mcp.CallToolParams{Name: "setting_write"})
		done <- outcome{res, err}
	}()
	call := next(t, fake.calls, "the call")
	srv.closeStdin()
	for { // until it takes nobody in any more
		conn, err := net.Dial("tcp", srv.addr)
		if err != nil {
			break
		}
		_ = conn.Close()
	}
	call.reply([]map[string]any{{"type": "text", "text": "changed"}}, false)
	got := next(t, done, "the answer")
	if got.err != nil || got.res.IsError || got.res.Content[0].(*mcp.TextContent).Text != "changed" {
		t.Fatalf("answer = %+v, %v", got.res, got.err)
	}
}

func TestCallsEndWhileMuxoraDoesNotRead(t *testing.T) {
	name := "muxora-test-ai-" + rand.Text()
	ln := listenPipe(t, name)
	defer ln.Close()
	go func() {
		if conn, err := ln.Accept(); err == nil {
			defer conn.Close()
			<-t.Context().Done()
		}
	}()
	link := newAppLink(context.Background(), "", "", name, "")
	large, _ := json.Marshal(map[string]string{"text": strings.Repeat("x", 4<<20)})

	type outcome struct {
		res *mcp.CallToolResult
		err error
	}
	call := func(ctx context.Context) <-chan outcome {
		done := make(chan outcome, 1)
		go func() {
			res, err := link.call(ctx, "terminal_input", large, "test", "")
			done <- outcome{res, err}
		}()
		return done
	}
	first := call(context.Background())
	ctx, cancel := context.WithCancel(context.Background())
	second := call(ctx)
	cancel()
	if got := next(t, second, "the end of the cancelled call"); got.err == nil {
		t.Fatalf("cancelled call gave %+v", got.res)
	}
	closed := make(chan struct{})
	go func() {
		link.close()
		close(closed)
	}()
	next(t, closed, "the end of the link")
	// What did not reach Muxora must not look as if it was done.
	if got := next(t, first, "the end of the first call"); got.err == nil && !got.res.IsError {
		t.Fatalf("call that was never read gave %+v", got.res)
	}
	if res, err := link.call(context.Background(), "state_read", nil, "test", ""); err != nil || !res.IsError {
		t.Fatalf("call after the end gave %+v, %v", res, err)
	}
}

func TestRemoteClientAddressFormatting(t *testing.T) {
	if got := remoteHost("127.0.0.1:51234"); got != "" {
		t.Fatalf("loopback IPv4 = %q, want empty", got)
	}
	if got := remoteHost("[::1]:51234"); got != "" {
		t.Fatalf("loopback IPv6 = %q, want empty", got)
	}
	if got := remoteHost("[::ffff:192.168.1.20]:51234"); got != "192.168.1.20" {
		t.Fatalf("mapped IPv4 = %q, want 192.168.1.20", got)
	}

	fake := startFakeMuxora(t)
	runCtx, stop := context.WithCancel(context.Background())
	defer stop()
	link := newAppLink(runCtx, "", "", fake.name, "")
	defer link.close()

	go func() {
		call := <-fake.calls
		call.reply([]map[string]any{{"type": "text", "text": call.Client}}, false)
	}()
	res, err := link.call(context.Background(), "state_read", nil, "Codex", remoteHost("192.168.1.20:44000"))
	if err != nil || res.IsError {
		t.Fatalf("link.call: res=%+v err=%v", res, err)
	}
	if got := res.Content[0].(*mcp.TextContent).Text; got != "Codex (192.168.1.20)" {
		t.Fatalf("client = %q, want %q", got, "Codex (192.168.1.20)")
	}
}
