// dwm_demura: low-luminance banding correction for OLED panels, applied inside DWM.
//
// Derived from dwm_lut (https://github.com/ledoge/dwm_lut) via the Windows 11 24H2 port by lauralex
// and the 25H2 maintenance fork https://github.com/0x401gg/dwm_lut-windows-25h2 (GPL-3.0).
// Changes: the 3D LUT is replaced by a per-pixel mask (ln of measured relative luminance) scaled by a
// luminance-dependent strength curve, both hot-reloaded from %SYSTEMROOT%\Temp\demura; the 25H2
// IsCandidateDirectFlipCompatible hook is disabled (its signature is a generic prologue).
// Licensed under the GNU General Public License v3.0, see LICENSE.
// dllmain.cpp : Defines the entry point for the DLL application.
#define WIN32_LEAN_AND_MEAN             // Exclude rarely-used stuff from Windows headers
// Windows Header Files
#include <windows.h>
#include <MinHook.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>
#include <psapi.h>
#include <cstdio>
#include <intrin.h>
#include "noise.h"

#include <io.h>
#include <string>
#include <sstream>
#include <iomanip>
#pragma comment (lib, "d3d11.lib") // Maybe un-useful
#pragma comment (lib, "d3dcompiler.lib")
#pragma comment (lib, "dxgi.lib") // Maybe un-useful
#pragma comment (lib, "uuid.lib") // Maybe un-useful
#pragma comment (lib, "dxguid.lib")


#pragma intrinsic(_ReturnAddress)

#define DITHER_GAMMA 2.2

#define RELEASE_IF_NOT_NULL(x) { if (x != NULL) { x->Release(); x = NULL; } }
#define _STRINGIFY(x) #x
#define STRINGIFY(x) _STRINGIFY(x)
#define LOG_FILE_PATH R"(%SYSTEMROOT%\Temp\demura\dwm_demura.log)"
#define MAX_LOG_FILE_SIZE 20 * 1024 * 1024
#define __LOG_ONLY_ONCE(x, y) if (static bool first_log_##y = true) { log_to_file(x); first_log_##y = false; }
#define _LOG_ONLY_ONCE(x, y) __LOG_ONLY_ONCE(x, y)
#define LOG_ONLY_ONCE(x) _LOG_ONLY_ONCE(x, __COUNTER__)
// een mislukte D3D-aanroep: loggen en het beeld ongewijzigd doorlaten
#define CHECK_HR(call) { HRESULT hr_ = (call); if (FAILED(hr_)) { LogFailure(#call, hr_); return false; } }
#define LOG_ADDRESS(prefix_message, address) \
	{ \
		std::stringstream ss; \
		ss << prefix_message << " 0x" << std::setw(sizeof(address) * 2) << std::setfill('0') << std::hex << (UINT_PTR)address; \
		log_to_file(ss.str().c_str()); \
	}


void log_to_file(const char* log_buf)
{
	// vast pad in de beveiligde installatiemap; geen instelbaar pad
	char logFilePath[MAX_PATH];
	ExpandEnvironmentStringsA(LOG_FILE_PATH, logFilePath, sizeof(logFilePath));

	FILE* pFile = fopen(logFilePath, "a");
	if (pFile == NULL)
	{
		return;
	}
	fseek(pFile, 0, SEEK_END);
	long size = ftell(pFile);
	if (size > MAX_LOG_FILE_SIZE)
	{
		if (_chsize(_fileno(pFile), 0) == -1)
		{
			fclose(pFile);
			return;
		}
	}
	fseek(pFile, 0, SEEK_END);
	fprintf(pFile, "%s\n", log_buf);
	fclose(pFile);
}

// Find relative address utility function
void* get_relative_address(void* instruction_address, int offset, int instruction_size)
{
	int relative_offset = *(int*)((unsigned char*)instruction_address + offset);

	return (unsigned char*)instruction_address + instruction_size + relative_offset;
}


const unsigned char COverlayContext_Present_bytes[] = {
	0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xec, 0x40, 0x48, 0x8b, 0xb1, 0x20,
	0x2c, 0x00, 0x00, 0x45, 0x8b, 0xd0, 0x48, 0x8b, 0xfa, 0x48, 0x8b, 0xd9, 0x48, 0x85, 0xf6, 0x0f, 0x85
};
const int IOverlaySwapChain_IDXGISwapChain_offset = -0x118;

const unsigned char COverlayContext_IsCandidateDirectFlipCompatbile_bytes[] = {
	0x48, 0x89, 0x7c, 0x24, 0x20, 0x55, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8b, 0xec, 0x48, 0x83,
	0xec, 0x40
};
const unsigned char COverlayContext_OverlaysEnabled_bytes[] = {
	0x75, 0x04, 0x32, 0xc0, 0xc3, 0xcc, 0x83, 0x79, 0x30, 0x01, 0x0f, 0x97, 0xc0, 0xc3
};

const int IOverlaySwapChain_HardwareProtected_offset = -0xbc;

/*
 * AOB for function: COverlayContext_Present_bytes_w11
 *
 * 40 53 55 56 57 41 56 41 57 48 81 EC 88 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 78 48
 *
 */
const unsigned char COverlayContext_Present_bytes_w11[] = {
	0x40, 0x53, 0x55, 0x56, 0x57, 0x41, 0x56, 0x41, 0x57, 0x48, 0x81, 0xEC, 0x88, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x05,
	'?', '?', '?', '?', 0x48, 0x33, 0xC4, 0x48, 0x89, 0x44, 0x24, 0x78, 0x48
};
const int IOverlaySwapChain_IDXGISwapChain_offset_w11 = 0xE0;

/*
 * AOB for function: COverlayContext_IsCandidateDirectFlipCompatbile_bytes_w11
 *
 * 40 55 53 56 57 41 54 41 55 41 56 41 57 48 8B EC 48 83 EC 68 48
 */
const unsigned char COverlayContext_IsCandidateDirectFlipCompatbile_bytes_w11[] = {
	0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8B, 0xEC, 0x48, 0x83, 0xEC,
	0x68, 0x48,
};

/*
 * AOB for function: COverlayContext_OverlaysEnabled_bytes_w11
 *
 * 83 3D ?? ?? ?? ?? ?? 75 04
 */
const unsigned char COverlayContext_OverlaysEnabled_bytes_w11[] = {
	0x83, 0x3D, '?', '?', '?', '?', '?', 0x75, 0x04
};

const int IOverlaySwapChain_HardwareProtected_offset_w11 = -0x144;


/**
 * AOB for function COverlayContext_Present_bytes_w11_24h2
 * 
 * 4C 8B DC 56 41 56
 */
const unsigned char COverlayContext_Present_bytes_w11_24h2[] = {
	0x4C, 0x8B, 0xDC, 0x56, 0x41, 0x56
};

const int IOverlaySwapChain_IDXGISwapChain_offset_w11_24h2 = 0x108; // wrt OverlaySwapChain

const unsigned char COverlayContext_IsCandidateDirectFlipCompatbile_bytes_w11_24h2[] = {
	0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, '?', 0x48, 0x89, 0x68, '?', 0x48, 0x89, 0x70, '?', 0x48, 0x89, 0x78, '?', 0x41, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x33, 0xDB
};

const unsigned char COverlayContext_OverlaysEnabled_bytes_relative_w11_24h2[] = {
	0xE8, '?', '?', '?', '?', 0x84, 0xC0, 0xB8, 0x04, 0x00, 0x00, 0x00
};

const int IOverlaySwapChain_HardwareProtected_offset_w11_24h2 = 0x64;


/**
 * AOB for function COverlayContext_Present_bytes_w11_25h2
 *
 * 40 55 53 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 F9 48 81 EC F8 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 45 EF 4C 8B 65 ?? 48 8B D9
 */
const unsigned char COverlayContext_Present_bytes_w11_25h2[] = {
	0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0x6C,
	0x24, 0xF9, 0x48, 0x81, 0xEC, 0xF8, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x05,
	'?', '?', '?', '?', 0x48, 0x33, 0xC4, 0x48, 0x89, 0x45, 0xEF, 0x4C, 0x8B, 0x65, '?', 0x48, 0x8B, 0xD9
};

// 26300: uit dwmcore.dll + PDB (COverlayContext::Present, RVA 0x185890)
const unsigned char COverlayContext_Present_bytes_w11_26300[] = {
	0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0x6C, 0x24, 0xF9, 0x48, 0x81, 0xEC, 0x98, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x05, '?', '?', '?', '?', 0x48, 0x33, 0xC4, 0x48, 0x89, 0x45, 0xEF, 0x4C, 0x8B, 0x6D, 0x77, 0x48, 0x8B, 0xF9
};

/**
 * AOB for function COverlayContext_IsCandidateDirectFlipCompatbile_bytes_w11_25h2
 *
 * 48 8B C4 48 89 58 08 48 89 68 10 48 89 70 18 48 89 78 20 41 56 48 83 EC 20 33 DB
 */
const unsigned char COverlayContext_IsCandidateDirectFlipCompatbile_bytes_w11_25h2[] = {
	0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x08, 0x48, 0x89, 0x68, 0x10, 0x48, 0x89, 0x70, 0x18, 0x48,
	0x89, 0x78, 0x20, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x33, 0xDB
};

/**
 * AOB for function COverlayContext_OverlaysEnabled_bytes_w11_25h2
 *
 * 83 3D ?? ?? ?? ?? 05 74 09 83 79 28 01 0F 97 C0 C3
 */
const unsigned char COverlayContext_OverlaysEnabled_bytes_w11_25h2[] = {
	0x83, 0x3D, '?', '?', '?', '?', 0x05, 0x74, 0x09, 0x83, 0x79, 0x28, 0x01, 0x0F, 0x97, 0xC0, 0xC3
};

const int IOverlaySwapChain_HardwareProtected_offset_w11_25h2 = 0x4C;

bool isWindows11 = false;
bool isWindows11_24h2 = false;
bool isWindows11_25h2 = false;

static DWORD GetWindowsBuildNumber()
{
	typedef LONG (WINAPI* RtlGetVersion_t)(OSVERSIONINFOEXW*);
	HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
	RtlGetVersion_t rtlGetVersion = ntdll == NULL ? NULL :
		reinterpret_cast<RtlGetVersion_t>(GetProcAddress(ntdll, "RtlGetVersion"));
	if (rtlGetVersion == NULL)
		return 0;

	OSVERSIONINFOEXW version = {};
	version.dwOSVersionInfoSize = sizeof(version);
	return rtlGetVersion(&version) == 0 ? version.dwBuildNumber : 0;
}

// Pointer to DWM's OverlayTestMode global variable (found from OverlaysEnabled AOB)
static int* g_pOverlayTestMode = NULL;
static int g_originalOverlayTestMode = 0;
static bool g_overlayTestModeSaved = false;

bool aob_match_inverse(const void* buf1, const void* mask, const int buf_len)
{
	for (int i = 0; i < buf_len; ++i)
	{
		if (((unsigned char*)buf1)[i] != ((unsigned char*)mask)[i] && ((unsigned char*)mask)[i] != '?')
		{
			return true;
		}
	}
	return false;
}

char shaders[] = R"(
struct VS_INPUT {
	float2 pos : POSITION;
	float2 tex : TEXCOORD;
};

struct VS_OUTPUT {
	float4 pos : SV_POSITION;
	float2 tex : TEXCOORD;
};

Texture2D backBufferTex : register(t0);
Texture2D<float> maskTex : register(t1);   // ln(measured relative luminance), 1:1 with panel pixels
SamplerState smp : register(s0);

Texture2D noiseTex : register(t2);
SamplerState noiseSmp : register(s1);

cbuffer Params : register(b0) {
	float4 knotsL[2];   // strength curve knots: log10(nits), ascending
	float4 knotsS[2];   // strength at each knot
	float hdr;          // 1 = scRGB FP16 back buffer, 0 = 8-bit sRGB
	float sdrWhite;     // nits of SDR white, used to convert SDR code values to nits
	float nKnots;
	float debug;        // 1 = swap red/blue on corrected pixels, to confirm the hook works
};

static const float3 lumaCoeff = float3(0.2126, 0.7152, 0.0722);

float KnotL(int i) { return knotsL[i >> 2][i & 3]; }
float KnotS(int i) { return knotsS[i >> 2][i & 3]; }

// Piecewise-linear strength in log10(nits); clamped at both ends.
float Strength(float nits) {
	int n = (int)nKnots;
	if (n <= 0) return 0;
	float l = log10(max(nits, 1e-4));
	float prevL = KnotL(0), prevS = KnotS(0);
	if (l <= prevL) return prevS;
	[loop] for (int i = 1; i < n; i++) {
		float cl = KnotL(i), cs = KnotS(i);
		if (l <= cl) return lerp(prevS, cs, (l - prevL) / max(cl - prevL, 1e-6));
		prevL = cl; prevS = cs;
	}
	return prevS;
}

float3 OrderedDither(float3 rgb, float2 pos) {
	float3 low = floor(rgb * 255) / 255;
	float3 high = low + 1.0 / 255;

	float3 rgb_linear = pow(rgb,)" STRINGIFY(DITHER_GAMMA) R"();
	float3 low_linear = pow(low,)" STRINGIFY(DITHER_GAMMA) R"();
	float3 high_linear = pow(high,)" STRINGIFY(DITHER_GAMMA) R"();

	float noise = noiseTex.Sample(noiseSmp, pos / )" STRINGIFY(NOISE_SIZE) R"().x;
	float3 threshold = lerp(low_linear, high_linear, noise);

	return lerp(low, high, rgb_linear > threshold);
}

VS_OUTPUT VS(VS_INPUT input) {
	VS_OUTPUT output;
	output.pos = float4(input.pos, 0, 1);
	output.tex = input.tex;
	return output;
}

// Correction: out = in * r^(-s(L)), i.e. divide out the panel's relative luminance r by a fraction
// s that depends on how bright the pixel is (banding only matters near black).
float4 PS(VS_OUTPUT input) : SV_TARGET{
	float3 sample = backBufferTex.Sample(smp, input.tex).rgb;
	if (debug > 0.5) return float4(sample.bgr, 1);
	float lnr = maskTex.Load(int3(input.pos.xy, 0));

	if (hdr > 0.5) {
		float nits = dot(sample, lumaCoeff) * 80;   // scRGB 1.0 = 80 nits
		float gain = exp(-Strength(nits) * lnr);
		return float4(sample * gain, 1);
	}
	else {
		float3 lin = pow(saturate(sample), )" STRINGIFY(DITHER_GAMMA) R"();
		float nits = dot(lin, lumaCoeff) * sdrWhite;
		float gain = exp(-Strength(nits) * lnr);
		float3 res = pow(saturate(lin * gain), 1 / )" STRINGIFY(DITHER_GAMMA) R"();
		return float4(OrderedDither(res, input.pos.xy), 1);
	}
}
)";

ID3D11Device* device;
ID3D11DeviceContext* deviceContext;
ID3D11VertexShader* vertexShader;
ID3D11PixelShader* pixelShader;
ID3D11InputLayout* inputLayout;

ID3D11Buffer* vertexBuffer;
UINT numVerts;
UINT stride;
UINT offset;

D3D11_TEXTURE2D_DESC backBufferDesc;
D3D11_TEXTURE2D_DESC textureDesc[2];

ID3D11SamplerState* samplerState;
ID3D11Texture2D* texture[2];
ID3D11ShaderResourceView* textureView[2];

ID3D11SamplerState* noiseSamplerState;
ID3D11ShaderResourceView* noiseTextureView;

ID3D11Buffer* constantBuffer;

static void LogFailure(const char* what, HRESULT hr)
{
	static int count = 0;   // niet elk frame blijven schrijven
	if (count >= 20) return;
	count++;
	char message[512];
	snprintf(message, sizeof(message), "failed (hr=0x%08lX): %s", (unsigned long)hr, what);
	log_to_file(message);
}

void DrawRectangle(struct tagRECT* rect, int index)
{
	float width = backBufferDesc.Width;
	float height = backBufferDesc.Height;

	float screenLeft = rect->left / width;
	float screenTop = rect->top / height;
	float screenRight = rect->right / width;
	float screenBottom = rect->bottom / height;

	float left = screenLeft * 2 - 1;
	float top = screenTop * -2 + 1;
	float right = screenRight * 2 - 1;
	float bottom = screenBottom * -2 + 1;

	width = textureDesc[index].Width;
	height = textureDesc[index].Height;
	float texLeft = rect->left / width;
	float texTop = rect->top / height;
	float texRight = rect->right / width;
	float texBottom = rect->bottom / height;

	float vertexData[] = {
		left, bottom, texLeft, texBottom,
		left, top, texLeft, texTop,
		right, bottom, texRight, texBottom,
		right, top, texRight, texTop
	};

	D3D11_MAPPED_SUBRESOURCE resource;
	HRESULT mapped = deviceContext->Map(vertexBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &resource);
	if (FAILED(mapped)) { LogFailure("Map vertex buffer", mapped); return; }
	memcpy(resource.pData, vertexData, stride * numVerts);
	deviceContext->Unmap(vertexBuffer, 0);

	deviceContext->IASetVertexBuffers(0, 1, &vertexBuffer, &stride, &offset);

	deviceContext->Draw(numVerts, 0);
}

// ---- demura: panel banding correction -------------------------------------------------------
// Config and mask live in DEMURA_FOLDER. The config is re-read whenever its timestamp changes, so
// the strength curve can be tuned live. Mask: raw little-endian float32, width*height values of
// ln(relative luminance), already averaged over the panel's pixel-shift range.
#define DEMURA_FOLDER "%SYSTEMROOT%\\Temp\\demura"
#define DEMURA_MAX_KNOTS 8
#define DEMURA_RELOAD_MS 500

struct DemuraConfig
{
	bool enabled;
	char maskFile[MAX_PATH];
	int maskWidth;
	int maskHeight;
	float sdrWhite;
	bool debug;
	int nKnots;
	float knotNits[DEMURA_MAX_KNOTS];
	float knotStrength[DEMURA_MAX_KNOTS];
};

static DemuraConfig g_cfg = {};
static bool g_demuraLoaded = false;          // config parsed at attach; hooks stay installed while true
static bool g_maskDirty = true;              // (re)upload mask texture on next frame
static float* g_maskData = NULL;
static ID3D11ShaderResourceView* g_maskView = NULL;
static FILETIME g_cfgTime = {}, g_maskTime = {};
static ULONGLONG g_lastReloadCheck = 0;

static void DemuraPath(char* out, const char* name)
{
	char folder[MAX_PATH];
	ExpandEnvironmentStringsA(DEMURA_FOLDER, folder, sizeof(folder));
	sprintf_s(out, MAX_PATH, "%s\\%s", folder, name);
}

static bool GetWriteTime(const char* path, FILETIME* out)
{
	WIN32_FILE_ATTRIBUTE_DATA data;
	if (!GetFileAttributesExA(path, GetFileExInfoStandard, &data)) return false;
	*out = data.ftLastWriteTime;
	return true;
}

// key=value lines; curve=nits:strength,nits:strength,... (ascending nits)
static bool ParseDemuraConfig(DemuraConfig* cfg)
{
	char path[MAX_PATH];
	DemuraPath(path, "config.txt");
	FILE* file = fopen(path, "r");
	if (file == NULL) return false;

	DemuraConfig c = {};
	c.enabled = true;
	c.sdrWhite = 200;
	strcpy_s(c.maskFile, "mask.f32");

	char line[512];
	while (fgets(line, sizeof(line), file))
	{
		line[strcspn(line, "\r\n")] = '\0';
		char* eq = strchr(line, '=');
		if (line[0] == '#' || eq == NULL) continue;
		*eq = '\0';
		const char* key = line;
		const char* val = eq + 1;
		if (!strcmp(key, "enabled")) c.enabled = atoi(val) != 0;
		else if (!strcmp(key, "mask")) strncpy_s(c.maskFile, val, _TRUNCATE);
		else if (!strcmp(key, "mask_width")) c.maskWidth = atoi(val);
		else if (!strcmp(key, "mask_height")) c.maskHeight = atoi(val);
		else if (!strcmp(key, "sdr_white_nits")) c.sdrWhite = (float)atof(val);
		else if (!strcmp(key, "debug_swap_red_blue")) c.debug = atoi(val) != 0;
		else if (!strcmp(key, "curve"))
		{
			const char* p = val;
			while (*p && c.nKnots < DEMURA_MAX_KNOTS)
			{
				float nits, strength;
				if (sscanf_s(p, "%f:%f", &nits, &strength) != 2 || nits <= 0) break;
				if (c.nKnots > 0 && nits <= c.knotNits[c.nKnots - 1]) break;   // must ascend
				c.knotNits[c.nKnots] = nits;
				c.knotStrength[c.nKnots] = strength;
				c.nKnots++;
				p = strchr(p, ',');
				if (p == NULL) break;
				p++;
			}
		}
	}
	fclose(file);

	// the mask name must stay inside the demura folder
	if (strpbrk(c.maskFile, "\\/:") != NULL || strstr(c.maskFile, "..") != NULL) return false;
	if (c.maskWidth <= 0 || c.maskHeight <= 0 || c.maskWidth > 16384 || c.maskHeight > 16384) return false;
	if (!(c.sdrWhite > 0 && c.sdrWhite < 10000)) c.sdrWhite = 200;
	for (int i = 0; i < c.nKnots; i++)
		if (!(c.knotStrength[i] >= -3 && c.knotStrength[i] <= 3)) c.knotStrength[i] = 0;

	*cfg = c;
	return true;
}

static bool LoadMaskData(const DemuraConfig* cfg)
{
	char path[MAX_PATH];
	DemuraPath(path, cfg->maskFile);
	FILE* file = fopen(path, "rb");
	if (file == NULL) return false;
	size_t count = (size_t)cfg->maskWidth * cfg->maskHeight;
	float* data = (float*)malloc(count * sizeof(float));
	bool ok = data != NULL && fread(data, sizeof(float), count, file) == count;
	fclose(file);
	if (ok)
	{
		for (size_t i = 0; i < count; i++)
			if (!(data[i] > -2 && data[i] < 2)) data[i] = 0;   // NaN/garbage guard
		free(g_maskData);
		g_maskData = data;
		GetWriteTime(path, &g_maskTime);
		g_maskDirty = true;
	}
	else
	{
		free(data);
	}
	return ok;
}

static bool LoadDemura()
{
	char path[MAX_PATH];
	DemuraPath(path, "config.txt");
	if (!ParseDemuraConfig(&g_cfg) || !LoadMaskData(&g_cfg))
	{
		LOG_ONLY_ONCE("demura: config.txt or mask could not be loaded")
		return false;
	}
	GetWriteTime(path, &g_cfgTime);
	char msg[256];
	sprintf_s(msg, "demura: loaded mask %s %dx%d, %d curve knots, sdr_white=%.0f, enabled=%d",
		g_cfg.maskFile, g_cfg.maskWidth, g_cfg.maskHeight, g_cfg.nKnots, g_cfg.sdrWhite, g_cfg.enabled);
	LOG_ONLY_ONCE(msg)
	return true;
}

// Called from the Present hook (DWM render thread), rate limited.
static void DemuraCheckReload()
{
	ULONGLONG now = GetTickCount64();
	if (now - g_lastReloadCheck < DEMURA_RELOAD_MS) return;
	g_lastReloadCheck = now;

	char path[MAX_PATH];
	FILETIME t;
	DemuraPath(path, "config.txt");
	if (GetWriteTime(path, &t) && CompareFileTime(&t, &g_cfgTime) != 0)
	{
		g_cfgTime = t;
		DemuraConfig c;
		if (ParseDemuraConfig(&c))
		{
			bool maskChanged = strcmp(c.maskFile, g_cfg.maskFile) != 0 ||
				c.maskWidth != g_cfg.maskWidth || c.maskHeight != g_cfg.maskHeight;
			DemuraConfig old = g_cfg;
			g_cfg = c;
			if (maskChanged && !LoadMaskData(&g_cfg)) g_cfg = old;   // keep the working mask
		}
	}
	DemuraPath(path, g_cfg.maskFile);
	if (GetWriteTime(path, &t) && CompareFileTime(&t, &g_maskTime) != 0)
		LoadMaskData(&g_cfg);
}

static bool DemuraUploadMask()
{
	if (!g_maskDirty) return g_maskView != NULL;
	g_maskDirty = false;
	if (g_maskData == NULL) return false;

	D3D11_TEXTURE2D_DESC desc = {};
	desc.Width = g_cfg.maskWidth;
	desc.Height = g_cfg.maskHeight;
	desc.MipLevels = 1;
	desc.ArraySize = 1;
	desc.Format = DXGI_FORMAT_R32_FLOAT;
	desc.SampleDesc.Count = 1;
	desc.Usage = D3D11_USAGE_IMMUTABLE;
	desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

	D3D11_SUBRESOURCE_DATA initData = {};
	initData.pSysMem = g_maskData;
	initData.SysMemPitch = g_cfg.maskWidth * sizeof(float);

	ID3D11Texture2D* tex = NULL;
	ID3D11ShaderResourceView* view = NULL;
	// oude maskertextuur eerst los: bij een fout liever geen correctie dan een verkeerde maat
	RELEASE_IF_NOT_NULL(g_maskView)
	CHECK_HR(device->CreateTexture2D(&desc, &initData, &tex))
	HRESULT hr = device->CreateShaderResourceView(tex, NULL, &view);
	tex->Release();
	if (FAILED(hr)) { LogFailure("mask view", hr); return false; }

	g_maskView = view;
	free(g_maskData);   // the GPU copy is all we need until the file changes
	g_maskData = NULL;
	LOG_ONLY_ONCE("demura: mask texture uploaded")
	return true;
}

bool InitializeStuff(ID3D11Device* inputDevice)
{
	device = inputDevice;
	device->AddRef();
	LOG_ONLY_ONCE("Device successfully gathered")
	LOG_ADDRESS("The device address is: ", device)

	device->GetImmediateContext(&deviceContext);
	LOG_ONLY_ONCE("Got context after device")
	LOG_ADDRESS("The Device context is located at address: ", deviceContext)
	{
		ID3DBlob* vsBlob = NULL;
		ID3DBlob* compile_error_interface = NULL;
		LOG_ONLY_ONCE(("Trying to compile vshader with this code:\n" + std::string(shaders)).c_str())
		HRESULT compiled = D3DCompile(shaders, sizeof shaders, NULL, NULL, NULL, "VS", "vs_5_0", 0, 0, &vsBlob,
			&compile_error_interface);
		if (compile_error_interface) compile_error_interface->Release();
		if (FAILED(compiled)) { LogFailure("compile VS", compiled); return false; }


		LOG_ONLY_ONCE("Vertex shader compiled successfully")
		CHECK_HR(device->CreateVertexShader(vsBlob->GetBufferPointer(),
			vsBlob->GetBufferSize(), NULL, &vertexShader))


		LOG_ONLY_ONCE("Vertex shader created successfully")
		D3D11_INPUT_ELEMENT_DESC inputElementDesc[] =
		{
			{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
			{
				"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT,
				D3D11_INPUT_PER_VERTEX_DATA, 0
			}
		};
		CHECK_HR(device->CreateInputLayout(inputElementDesc, ARRAYSIZE(inputElementDesc),
			vsBlob->GetBufferPointer(),
			vsBlob->GetBufferSize(), &inputLayout))

		vsBlob->Release();
	}
	{
		ID3DBlob* psBlob = NULL;
		ID3DBlob* compile_error_interface = NULL;
		HRESULT compiled = D3DCompile(shaders, sizeof shaders, NULL, NULL, NULL, "PS", "ps_5_0", 0, 0, &psBlob,
			&compile_error_interface);
		if (compile_error_interface) compile_error_interface->Release();
		if (FAILED(compiled)) { LogFailure("compile PS", compiled); return false; }

		LOG_ONLY_ONCE("Pixel shader compiled successfully")
		HRESULT created = device->CreatePixelShader(psBlob->GetBufferPointer(),
		                          psBlob->GetBufferSize(), NULL, &pixelShader);
		psBlob->Release();
		if (FAILED(created)) { LogFailure("CreatePixelShader", created); return false; }
	}
	{
		stride = 4 * sizeof(float);
		numVerts = 4;
		offset = 0;

		D3D11_BUFFER_DESC vertexBufferDesc = {};
		vertexBufferDesc.ByteWidth = stride * numVerts;
		vertexBufferDesc.Usage = D3D11_USAGE_DYNAMIC;
		vertexBufferDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
		vertexBufferDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

		CHECK_HR(device->CreateBuffer(&vertexBufferDesc, NULL, &vertexBuffer))
	}
	{
		D3D11_SAMPLER_DESC samplerDesc = {};
		samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
		samplerDesc.AddressU = samplerDesc.AddressV = samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		samplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;

		CHECK_HR(device->CreateSamplerState(&samplerDesc, &samplerState))
	}
	{
		D3D11_SAMPLER_DESC samplerDesc = {};
		samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
		samplerDesc.AddressU = samplerDesc.AddressV = samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
		samplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;

		CHECK_HR(device->CreateSamplerState(&samplerDesc, &noiseSamplerState))
	}
	{
		D3D11_TEXTURE2D_DESC desc = {};
		desc.Width = NOISE_SIZE;
		desc.Height = NOISE_SIZE;
		desc.MipLevels = 1;
		desc.ArraySize = 1;
		desc.Format = DXGI_FORMAT_R32_FLOAT;
		desc.SampleDesc.Count = 1;
		desc.SampleDesc.Quality = 0;
		desc.Usage = D3D11_USAGE_IMMUTABLE;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

		float noise[NOISE_SIZE][NOISE_SIZE];

		for (int i = 0; i < NOISE_SIZE; i++)
		{
			for (int j = 0; j < NOISE_SIZE; j++)
			{
				noise[i][j] = (noiseBytes[i][j] + 0.5) / 256;
			}
		}

		D3D11_SUBRESOURCE_DATA initData;
		initData.pSysMem = noise;
		initData.SysMemPitch = sizeof(noise[0]);

		ID3D11Texture2D* tex = NULL;
		CHECK_HR(device->CreateTexture2D(&desc, &initData, &tex))
		CHECK_HR(device->CreateShaderResourceView((ID3D11Resource*)tex, NULL, &noiseTextureView))
		tex->Release();
	}
	{
		D3D11_BUFFER_DESC constantBufferDesc = {};
		constantBufferDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		constantBufferDesc.ByteWidth = 80;   // matches cbuffer Params in the shader
		constantBufferDesc.Usage = D3D11_USAGE_DYNAMIC;
		constantBufferDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

		CHECK_HR(device->CreateBuffer(&constantBufferDesc, NULL, &constantBuffer))
		LOG_ONLY_ONCE("Final buffer created in InitializeStuff")
	}
	return true;
}

void UninitializeStuff()
{
	RELEASE_IF_NOT_NULL(device)
	RELEASE_IF_NOT_NULL(deviceContext)
	RELEASE_IF_NOT_NULL(vertexShader)
	RELEASE_IF_NOT_NULL(pixelShader)
	RELEASE_IF_NOT_NULL(inputLayout)
	RELEASE_IF_NOT_NULL(vertexBuffer)
	RELEASE_IF_NOT_NULL(samplerState)
	for (int i = 0; i < 2; i++)
	{
		RELEASE_IF_NOT_NULL(texture[i])
		RELEASE_IF_NOT_NULL(textureView[i])
	}
	RELEASE_IF_NOT_NULL(noiseSamplerState)
	RELEASE_IF_NOT_NULL(noiseTextureView)
	RELEASE_IF_NOT_NULL(constantBuffer)
	RELEASE_IF_NOT_NULL(g_maskView)
	free(g_maskData);
	g_maskData = NULL;
	g_maskDirty = true;
	memset(textureDesc, 0, sizeof(textureDesc));
}

// Zorgt dat alle D3D-objecten bij dit device horen. Opnieuw opbouwen na een driverreset;
// een half mislukte initialisatie wordt opgeruimd en hooguit drie keer opnieuw geprobeerd.
static bool EnsureDevice(ID3D11Device* current)
{
	static int failures = 0;
	static ULONGLONG retryAt = 0, lastUse = 0;
	const ULONGLONG now = GetTickCount64();
	if (device == current) { lastUse = now; return true; }
	if (device != NULL)
	{
		// een tweede videokaart die tegelijk actief is niet steeds laten wisselen
		if (device->GetDeviceRemovedReason() == S_OK && now - lastUse < 5000) return false;
		UninitializeStuff();
	}
	if (failures >= 3 || now < retryAt) return false;
	if (!InitializeStuff(current))
	{
		UninitializeStuff();
		failures++;
		retryAt = now + 5000;
		return false;
	}
	failures = 0;
	lastUse = now;
	if (g_maskData == NULL) LoadMaskData(&g_cfg);
	return true;
}

// Shared rendering core. Does NOT release backBuffer - caller handles it.
bool RenderLUT(ID3D11Texture2D* backBuffer, struct tagRECT* rects, int numRects)
{
	ID3D11RenderTargetView* renderTargetView = NULL;

	D3D11_TEXTURE2D_DESC newBackBufferDesc;
	backBuffer->GetDesc(&newBackBufferDesc);

	char desc_message[256];
	sprintf(desc_message, "RenderLUT: format=%u width=%u height=%u numRects=%d", newBackBufferDesc.Format, newBackBufferDesc.Width, newBackBufferDesc.Height, numRects);
	LOG_ONLY_ONCE(desc_message)

	int index = -1;
	if (newBackBufferDesc.Format == DXGI_FORMAT_B8G8R8A8_UNORM)
	{
		index = 0;
	}
	else if (newBackBufferDesc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT)
	{
		index = 1;
	}

	DemuraCheckReload();
	if (index == -1 || !g_cfg.enabled)
	{
		return false;
	}
	// the mask is in panel pixels, so only a back buffer of exactly that size can be corrected
	if ((int)newBackBufferDesc.Width != g_cfg.maskWidth || (int)newBackBufferDesc.Height != g_cfg.maskHeight)
	{
		char message[256];
		sprintf(message, "demura: back buffer %ux%u does not match mask %dx%d, skipping",
			newBackBufferDesc.Width, newBackBufferDesc.Height, g_cfg.maskWidth, g_cfg.maskHeight);
		LOG_ONLY_ONCE(message)
		return false;
	}
	ID3D11Device* current = NULL;
	backBuffer->GetDevice(&current);
	const bool ready = EnsureDevice(current);
	current->Release();
	if (!ready) return false;

	if (!DemuraUploadMask())
	{
		LOG_ONLY_ONCE("demura: mask texture upload failed")
		return false;
	}

	D3D11_TEXTURE2D_DESC oldTextureDesc = textureDesc[index];
	if (newBackBufferDesc.Width > oldTextureDesc.Width || newBackBufferDesc.Height > oldTextureDesc.Height)
	{
		UINT newWidth = max(newBackBufferDesc.Width, oldTextureDesc.Width);
		UINT newHeight = max(newBackBufferDesc.Height, oldTextureDesc.Height);

		D3D11_TEXTURE2D_DESC newTextureDesc;

		newTextureDesc = newBackBufferDesc;
		newTextureDesc.Width = newWidth;
		newTextureDesc.Height = newHeight;
		newTextureDesc.Usage = D3D11_USAGE_DEFAULT;
		newTextureDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		newTextureDesc.CPUAccessFlags = 0;
		newTextureDesc.MiscFlags = 0;

		// pas vervangen als beide gelukt zijn, anders volgende keer opnieuw
		ID3D11Texture2D* newTexture = NULL;
		ID3D11ShaderResourceView* newView = NULL;
		CHECK_HR(device->CreateTexture2D(&newTextureDesc, NULL, &newTexture))
		HRESULT viewed = device->CreateShaderResourceView((ID3D11Resource*)newTexture, NULL, &newView);
		if (FAILED(viewed)) { newTexture->Release(); LogFailure("copy texture view", viewed); return false; }
		RELEASE_IF_NOT_NULL(textureView[index])
		RELEASE_IF_NOT_NULL(texture[index])
		texture[index] = newTexture;
		textureView[index] = newView;
		textureDesc[index] = newTextureDesc;
	}

	backBufferDesc = newBackBufferDesc;

	CHECK_HR(device->CreateRenderTargetView((ID3D11Resource*)backBuffer, NULL, &renderTargetView))
	const D3D11_VIEWPORT d3d11_viewport(0, 0, backBufferDesc.Width, backBufferDesc.Height, 0.0f, 1.0f);
	deviceContext->RSSetViewports(1, &d3d11_viewport);

	deviceContext->OMSetRenderTargets(1, &renderTargetView, NULL);
	renderTargetView->Release();

	deviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	deviceContext->IASetInputLayout(inputLayout);

	deviceContext->VSSetShader(vertexShader, NULL, 0);
	deviceContext->PSSetShader(pixelShader, NULL, 0);

	deviceContext->PSSetShaderResources(0, 1, &textureView[index]);
	deviceContext->PSSetShaderResources(1, 1, &g_maskView);
	deviceContext->PSSetSamplers(0, 1, &samplerState);

	deviceContext->PSSetShaderResources(2, 1, &noiseTextureView);
	deviceContext->PSSetSamplers(1, 1, &noiseSamplerState);

	// layout of cbuffer Params: knotsL[8], knotsS[8], hdr, sdrWhite, nKnots, debug
	float constantData[20] = {};
	for (int i = 0; i < g_cfg.nKnots; i++)
	{
		constantData[i] = log10f(g_cfg.knotNits[i]);
		constantData[8 + i] = g_cfg.knotStrength[i];
	}
	constantData[16] = index == 1 ? 1.0f : 0.0f;
	constantData[17] = g_cfg.sdrWhite;
	constantData[18] = (float)g_cfg.nKnots;
	constantData[19] = g_cfg.debug ? 1.0f : 0.0f;

	D3D11_MAPPED_SUBRESOURCE resource;
	CHECK_HR(deviceContext->Map((ID3D11Resource*)constantBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0,
		&resource))
	memcpy(resource.pData, constantData, sizeof(constantData));
	deviceContext->Unmap((ID3D11Resource*)constantBuffer, 0);

	deviceContext->PSSetConstantBuffers(0, 1, &constantBuffer);

	for (int i = 0; i < numRects; i++)
	{
		D3D11_BOX sourceRegion;
		sourceRegion.left = rects[i].left;
		sourceRegion.right = rects[i].right;
		sourceRegion.top = rects[i].top;
		sourceRegion.bottom = rects[i].bottom;
		sourceRegion.front = 0;
		sourceRegion.back = 1;

		deviceContext->CopySubresourceRegion((ID3D11Resource*)texture[index], 0, rects[i].left,
		                                     rects[i].top, 0, (ID3D11Resource*)backBuffer, 0, &sourceRegion);
		DrawRectangle(&rects[i], index);
	}

	return true;
}

bool ApplyLUT(IDXGISwapChain* swapChain, struct tagRECT* rects, int numRects)
{
	try
	{
		ID3D11Texture2D* backBuffer;
		CHECK_HR(swapChain->GetBuffer(0, IID_ID3D11Texture2D, (void**)&backBuffer))

		bool result = RenderLUT(backBuffer, rects, numRects);
		backBuffer->Release();
		return result;
	}
	catch (std::exception& ex)
	{
		std::stringstream ex_message;
		ex_message << "Exception caught at line " << __LINE__ << ": " << ex.what() << std::endl;
		LOG_ONLY_ONCE(ex_message.str().c_str())
		return false;
	}
	catch (...)
	{
		std::stringstream ex_message;
		ex_message << "Exception caught at line " << __LINE__ << std::endl;
		LOG_ONLY_ONCE(ex_message.str().c_str())
		return false;
	}
}

// Apply LUT directly from a back buffer texture (25H2 path - no swap chain needed)
bool ApplyLUTDirect(ID3D11Texture2D* backBuffer, struct tagRECT* rects, int numRects)
{
	try
	{
		return RenderLUT(backBuffer, rects, numRects);
	}
	catch (std::exception& ex)
	{
		std::stringstream ex_message;
		ex_message << "Exception caught at line " << __LINE__ << ": " << ex.what() << std::endl;
		LOG_ONLY_ONCE(ex_message.str().c_str())
		return false;
	}
	catch (...)
	{
		std::stringstream ex_message;
		ex_message << "Exception caught at line " << __LINE__ << std::endl;
		LOG_ONLY_ONCE(ex_message.str().c_str())
		return false;
	}
}

typedef struct rectVec
{
	struct tagRECT* start;
	struct tagRECT* end;
	struct tagRECT* cap;
} rectVec;

typedef long (COverlayContext_Present_t)(void*, void*, unsigned int, rectVec*, unsigned int, bool);
typedef long long (COverlayContext_Present_24h2_t)(void*, void*, unsigned int, rectVec*, int, void*, bool);

// Get back buffer texture from overlaySwapChain on 25H2
// On 25H2, no IDXGISwapChain exists. Instead: overlaySwapChain->vt[24]() -> result->vt[19]() -> QI(ID3D11Texture2D)
static ID3D11Texture2D* GetBackBuffer_25H2(void* overlaySwapChain)
{
	__try
	{
		if (!overlaySwapChain)
		{
			LOG_ONLY_ONCE("25H2 back-buffer lookup failed: overlaySwapChain is null")
			return NULL;
		}

		void** vt = *(void***)overlaySwapChain;
		if (!vt)
		{
			LOG_ONLY_ONCE("25H2 back-buffer lookup failed: overlaySwapChain vtable is null")
			return NULL;
		}

		typedef void* (__fastcall *VirtFunc)(void*);

		VirtFunc func1 = (VirtFunc)vt[24];
		if (!func1)
		{
			LOG_ONLY_ONCE("25H2 back-buffer lookup failed: vt[24] is null")
			return NULL;
		}

		void* r1 = func1(overlaySwapChain);
		if (!r1)
		{
			LOG_ONLY_ONCE("25H2 back-buffer lookup failed: vt[24]() returned null")
			return NULL;
		}

		void** vt2 = *(void***)r1;
		if (!vt2)
		{
			LOG_ONLY_ONCE("25H2 back-buffer lookup failed: second vtable is null")
			return NULL;
		}

		VirtFunc func2 = (VirtFunc)vt2[19];
		if (!func2)
		{
			LOG_ONLY_ONCE("25H2 back-buffer lookup failed: vt2[19] is null")
			return NULL;
		}

		void* r2 = func2(r1);
		if (!r2)
		{
			LOG_ONLY_ONCE("25H2 back-buffer lookup failed: vt2[19]() returned null")
			return NULL;
		}

		ID3D11Texture2D* tex = NULL;
		HRESULT hr = ((IUnknown*)r2)->QueryInterface(IID_ID3D11Texture2D, (void**)&tex);
		if (FAILED(hr) || !tex)
		{
			char message_buf[160];
			sprintf(message_buf, "25H2 back-buffer lookup failed: QI(ID3D11Texture2D) hr=0x%08X tex=0x%p", hr, tex);
			LOG_ONLY_ONCE(message_buf)
			return NULL;
		}

		LOG_ONLY_ONCE("25H2: Got texture via overlaySwapChain->vt[24]()->vt2[19]()->QI")
		return tex;
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		LOG_ONLY_ONCE("25H2 back-buffer lookup failed: structured exception")
		return NULL;
	}
}

COverlayContext_Present_t* COverlayContext_Present_orig = NULL;
COverlayContext_Present_t* COverlayContext_Present_real_orig = NULL;

COverlayContext_Present_24h2_t* COverlayContext_Present_orig_24h2 = NULL;
COverlayContext_Present_24h2_t* COverlayContext_Present_real_orig_24h2 = NULL;

// telt threads die in een hook zitten, zodat ontladen daarop kan wachten
static volatile LONG g_inHook = 0;
struct HookGuard
{
	HookGuard() { InterlockedIncrement(&g_inHook); }
	~HookGuard() { InterlockedDecrement(&g_inHook); }
};

// NULL bij een beveiligd oppervlak of als de interne indeling niet klopt
static IDXGISwapChain* GetSwapChain(void* overlaySwapChain)
{
	__try
	{
		unsigned char* chain = (unsigned char*)overlaySwapChain;
		if (isWindows11_24h2)
		{
			if (*(bool*)(chain + IOverlaySwapChain_HardwareProtected_offset_w11_24h2)) return NULL;
			return *(IDXGISwapChain**)(chain + IOverlaySwapChain_IDXGISwapChain_offset_w11_24h2);
		}
		if (isWindows11)
		{
			if (*(bool*)(chain + IOverlaySwapChain_HardwareProtected_offset_w11)) return NULL;
			unsigned char* real = chain - *(int*)(chain - 4) - 0x1b0;
			return *(IDXGISwapChain**)(real + IOverlaySwapChain_IDXGISwapChain_offset_w11);
		}
		if (*(bool*)(chain + IOverlaySwapChain_HardwareProtected_offset)) return NULL;
		return *(IDXGISwapChain**)(chain + IOverlaySwapChain_IDXGISwapChain_offset);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		LOG_ONLY_ONCE("swap chain lookup failed: structured exception")
		return NULL;
	}
}

long long COverlayContext_Present_hook_24h2(void* self, void* overlaySwapChain, unsigned int a3, rectVec* rectVec,
	int a5, void* a6, bool a7)
{
	HookGuard guard;
	if (_ReturnAddress() < (void*)COverlayContext_Present_real_orig_24h2 || isWindows11_24h2 || isWindows11_25h2)
	{
			LOG_ONLY_ONCE("I am inside COverlayContext::Present hook inside the main if condition")
			std::stringstream overlay_swapchain_message;
			overlay_swapchain_message << "OverlaySwapChain address: 0x" << std::hex << overlaySwapChain
				<< " -- windows 11 25h2: " << isWindows11_25h2
				<< " -- windows 11 24h2: " << isWindows11_24h2
				<< " -- " << "windows 11: " << isWindows11;
			LOG_ONLY_ONCE(overlay_swapchain_message.str().c_str())

			if (isWindows11_25h2)
			{
				// 25H2: Get texture directly from overlaySwapChain via vtable chain
				ID3D11Texture2D* backBuffer = GetBackBuffer_25H2(overlaySwapChain);
				if (backBuffer)
				{
					ApplyLUTDirect(backBuffer, rectVec->start, rectVec->end - rectVec->start);
					backBuffer->Release();
				}
			}
			else
			{
				IDXGISwapChain* swapChain = GetSwapChain(overlaySwapChain);
				if (swapChain != NULL)
					ApplyLUT(swapChain, rectVec->start, rectVec->end - rectVec->start);
			}
	}

	return COverlayContext_Present_orig_24h2(self, overlaySwapChain, a3, rectVec, a5, a6, a7);
}


long COverlayContext_Present_hook(void* self, void* overlaySwapChain, unsigned int a3, rectVec* rectVec,
                                  unsigned int a5, bool a6)
{
	HookGuard guard;
	if (_ReturnAddress() < (void*)COverlayContext_Present_real_orig)
	{
		LOG_ONLY_ONCE("I am inside COverlayContext::Present hook inside the main if condition")

		IDXGISwapChain* swapChain = GetSwapChain(overlaySwapChain);
		if (swapChain != NULL)
			ApplyLUT(swapChain, rectVec->start, rectVec->end - rectVec->start);
	}

	return COverlayContext_Present_orig(self, overlaySwapChain, a3, rectVec, a5, a6);
}

typedef bool (COverlayContext_IsCandidateDirectFlipCompatbile_t)(void*, void*, void*, void*, int, unsigned int, bool,
                                                                 bool);
typedef bool (COverlayContext_IsCandidateDirectFlipCompatbile_24h2_t)(void*, void*, void*, void*, unsigned int, bool);

COverlayContext_IsCandidateDirectFlipCompatbile_t* COverlayContext_IsCandidateDirectFlipCompatbile_orig;
COverlayContext_IsCandidateDirectFlipCompatbile_24h2_t* COverlayContext_IsCandidateDirectFlipCompatbile_orig_24h2;

bool COverlayContext_IsCandidateDirectFlipCompatbile_hook_24h2(void* self, void* a2, void* a3, void* a4, unsigned int a5,
	bool a6)
{
	HookGuard guard;
	if (g_demuraLoaded)
	{
		return false;
	}
	return COverlayContext_IsCandidateDirectFlipCompatbile_orig_24h2(self, a2, a3, a4, a5, a6);
}

bool COverlayContext_IsCandidateDirectFlipCompatbile_hook(void* self, void* a2, void* a3, void* a4, int a5,
                                                          unsigned int a6, bool a7, bool a8)
{
	HookGuard guard;
	if (g_demuraLoaded)
	{
		return false;
	}
	return COverlayContext_IsCandidateDirectFlipCompatbile_orig(self, a2, a3, a4, a5, a6, a7, a8);
}

typedef bool (COverlayContext_OverlaysEnabled_t)(void*);

COverlayContext_OverlaysEnabled_t* COverlayContext_OverlaysEnabled_orig  = NULL;

bool COverlayContext_OverlaysEnabled_hook(void* self)
{
	HookGuard guard;
	if (g_demuraLoaded)
	{
		return false;
	}
	return COverlayContext_OverlaysEnabled_orig(self);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD fdwReason, LPVOID lpReserved)
{
	switch (fdwReason)
	{
	case DLL_PROCESS_ATTACH:
		{
			HMODULE dwmcore = GetModuleHandle(L"dwmcore.dll");
			MODULEINFO moduleInfo;
			if (dwmcore == NULL || !GetModuleInformation(GetCurrentProcess(), dwmcore, &moduleInfo, sizeof moduleInfo))
				return FALSE;

			const DWORD buildNumber = GetWindowsBuildNumber();
			if (buildNumber == 0)
				return FALSE;

			char startupMessage[256];
			sprintf(startupMessage, "DWM LUT loading: build=%lu", buildNumber);
			LOG_ONLY_ONCE(startupMessage)

			// Match exact servicing families. Treating every future build as 25H2 is
			// dangerous because these offsets point into undocumented DWM objects.
			isWindows11_25h2 = buildNumber == 26200 || buildNumber == 26300; // 26H2 = enablement package op 25H2
			isWindows11_24h2 = buildNumber == 26100;
			isWindows11 = buildNumber >= 22000 && buildNumber < 26100;

			if (buildNumber > 26300)
				return FALSE;

			if (isWindows11_25h2)
			{
				for (size_t i = 0; i <= moduleInfo.SizeOfImage - sizeof COverlayContext_OverlaysEnabled_bytes_w11_25h2; i++)
				{
					unsigned char* address = (unsigned char*)dwmcore + i;
					if (!COverlayContext_Present_orig_24h2 && sizeof COverlayContext_Present_bytes_w11_25h2 <= moduleInfo.
						SizeOfImage - i && (!aob_match_inverse(address, COverlayContext_Present_bytes_w11_25h2,
							sizeof COverlayContext_Present_bytes_w11_25h2) || !aob_match_inverse(address,
							COverlayContext_Present_bytes_w11_26300, sizeof COverlayContext_Present_bytes_w11_26300)))
					{
						COverlayContext_Present_orig_24h2 = (COverlayContext_Present_24h2_t*)address;
						COverlayContext_Present_real_orig_24h2 = COverlayContext_Present_orig_24h2;
					}
					else if (!COverlayContext_IsCandidateDirectFlipCompatbile_orig_24h2 && sizeof
						COverlayContext_IsCandidateDirectFlipCompatbile_bytes_w11_25h2 <= moduleInfo.SizeOfImage - i && !
						aob_match_inverse(
							address, COverlayContext_IsCandidateDirectFlipCompatbile_bytes_w11_25h2,
							sizeof COverlayContext_IsCandidateDirectFlipCompatbile_bytes_w11_25h2))
					{
						COverlayContext_IsCandidateDirectFlipCompatbile_orig_24h2 = (
							COverlayContext_IsCandidateDirectFlipCompatbile_24h2_t*)address;
					}
					else if (!COverlayContext_OverlaysEnabled_orig && sizeof COverlayContext_OverlaysEnabled_bytes_w11_25h2
						<= moduleInfo.SizeOfImage - i && !aob_match_inverse(
							address, COverlayContext_OverlaysEnabled_bytes_w11_25h2,
							sizeof COverlayContext_OverlaysEnabled_bytes_w11_25h2))
					{
						// 25H2 OverlaysEnabled is a direct function match (like W11)
						COverlayContext_OverlaysEnabled_orig = (COverlayContext_OverlaysEnabled_t*)address;

						// Extract the OverlayTestMode global variable address from the instruction:
						// 83 3D [rip_offset32] 05 = cmp dword ptr [rip+offset], 5
						// Global var addr = instruction_addr + 7 + *(int32_t*)(instruction_addr + 2)
						int rip_offset = *(int*)(address + 2);
						g_pOverlayTestMode = (int*)(address + 7 + rip_offset);
					}
					if (COverlayContext_Present_orig_24h2 && COverlayContext_IsCandidateDirectFlipCompatbile_orig_24h2 &&
						COverlayContext_OverlaysEnabled_orig)
					{
						break;
					}
				}
			}
			else if (isWindows11_24h2)
			{
				for (size_t i = 0; i <= moduleInfo.SizeOfImage - sizeof COverlayContext_OverlaysEnabled_bytes_relative_w11_24h2; i++)
				{
					unsigned char* address = (unsigned char*)dwmcore + i;
					if (!COverlayContext_Present_orig && sizeof COverlayContext_Present_bytes_w11_24h2 <= moduleInfo.
						SizeOfImage - i && !aob_match_inverse(address, COverlayContext_Present_bytes_w11_24h2,
							sizeof COverlayContext_Present_bytes_w11_24h2))
					{
						COverlayContext_Present_orig_24h2 = (COverlayContext_Present_24h2_t*)address;
						COverlayContext_Present_real_orig_24h2 = COverlayContext_Present_orig_24h2;
					}
					else if (!COverlayContext_IsCandidateDirectFlipCompatbile_orig && sizeof
						COverlayContext_IsCandidateDirectFlipCompatbile_bytes_w11_24h2 <= moduleInfo.SizeOfImage - i && !
						aob_match_inverse(
							address, COverlayContext_IsCandidateDirectFlipCompatbile_bytes_w11_24h2,
							sizeof COverlayContext_IsCandidateDirectFlipCompatbile_bytes_w11_24h2))
					{
						COverlayContext_IsCandidateDirectFlipCompatbile_orig_24h2 = (
							COverlayContext_IsCandidateDirectFlipCompatbile_24h2_t*)address;
					}
					else if (!COverlayContext_OverlaysEnabled_orig && sizeof COverlayContext_OverlaysEnabled_bytes_relative_w11_24h2
						<= moduleInfo.SizeOfImage - i && !aob_match_inverse(
							address, COverlayContext_OverlaysEnabled_bytes_relative_w11_24h2,
							sizeof COverlayContext_OverlaysEnabled_bytes_relative_w11_24h2))
					{


						COverlayContext_OverlaysEnabled_orig = (COverlayContext_OverlaysEnabled_t*)get_relative_address(address, 1, 5);
					}
					if (COverlayContext_Present_orig && COverlayContext_IsCandidateDirectFlipCompatbile_orig &&
						COverlayContext_OverlaysEnabled_orig)
					{
						break;
					}
				}
			}
			else if (isWindows11)
			{
				for (size_t i = 0; i <= moduleInfo.SizeOfImage - sizeof COverlayContext_OverlaysEnabled_bytes_w11; i++)
				{
					unsigned char* address = (unsigned char*)dwmcore + i;
					if (!COverlayContext_Present_orig && sizeof COverlayContext_Present_bytes_w11 <= moduleInfo.
						SizeOfImage - i && !aob_match_inverse(address, COverlayContext_Present_bytes_w11,
						                                      sizeof COverlayContext_Present_bytes_w11))
					{
						COverlayContext_Present_orig = (COverlayContext_Present_t*)address;
						COverlayContext_Present_real_orig = COverlayContext_Present_orig;
					}
					else if (!COverlayContext_IsCandidateDirectFlipCompatbile_orig && sizeof
						COverlayContext_IsCandidateDirectFlipCompatbile_bytes_w11 <= moduleInfo.SizeOfImage - i && !
						aob_match_inverse(
							address, COverlayContext_IsCandidateDirectFlipCompatbile_bytes_w11,
							sizeof COverlayContext_IsCandidateDirectFlipCompatbile_bytes_w11))
					{
						COverlayContext_IsCandidateDirectFlipCompatbile_orig = (
							COverlayContext_IsCandidateDirectFlipCompatbile_t*)address;
					}
					else if (!COverlayContext_OverlaysEnabled_orig && sizeof COverlayContext_OverlaysEnabled_bytes_w11
						<= moduleInfo.SizeOfImage - i && !aob_match_inverse(
							address, COverlayContext_OverlaysEnabled_bytes_w11,
							sizeof COverlayContext_OverlaysEnabled_bytes_w11))
					{
						COverlayContext_OverlaysEnabled_orig = (COverlayContext_OverlaysEnabled_t*)address;
					}
					if (COverlayContext_Present_orig && COverlayContext_IsCandidateDirectFlipCompatbile_orig &&
						COverlayContext_OverlaysEnabled_orig)
					{
						break;
					}
				}
			}
			else
			{
				for (size_t i = 0; i <= moduleInfo.SizeOfImage - sizeof(COverlayContext_Present_bytes); i++)
				{
					unsigned char* address = (unsigned char*)dwmcore + i;
					if (!COverlayContext_Present_orig && !memcmp(address, COverlayContext_Present_bytes,
					                                             sizeof(COverlayContext_Present_bytes)))
					{
						COverlayContext_Present_orig = (COverlayContext_Present_t*)address;
						COverlayContext_Present_real_orig = COverlayContext_Present_orig;
					}
					else if (!COverlayContext_IsCandidateDirectFlipCompatbile_orig && !memcmp(
						address, COverlayContext_IsCandidateDirectFlipCompatbile_bytes,
						sizeof(COverlayContext_IsCandidateDirectFlipCompatbile_bytes)))
					{
						static int found = 0;
						found++;
						if (found == 2)
						{
							COverlayContext_IsCandidateDirectFlipCompatbile_orig = (
								COverlayContext_IsCandidateDirectFlipCompatbile_t*)(address - 0xa);
						}
					}
					else if (!COverlayContext_OverlaysEnabled_orig && !memcmp(
						address, COverlayContext_OverlaysEnabled_bytes, sizeof(COverlayContext_OverlaysEnabled_bytes)))
					{
						COverlayContext_OverlaysEnabled_orig = (COverlayContext_OverlaysEnabled_t*)(address - 0x7);
					}
					if (COverlayContext_Present_orig && COverlayContext_IsCandidateDirectFlipCompatbile_orig &&
						COverlayContext_OverlaysEnabled_orig)
					{
						break;
					}
				}
			}

			g_demuraLoaded = LoadDemura();
			if (!g_demuraLoaded)
			{
				return FALSE;
			}
			// Present is the only hook required to apply a LUT. The DirectFlip and
			// OverlaysEnabled helpers are private DWM implementation details and have
			// changed independently in cumulative updates. Keep them optional on the
			// modern path so an unrelated signature change does not prevent the DLL
			// from loading at all.
			const bool foundPresent = isWindows11_24h2 || isWindows11_25h2
				? COverlayContext_Present_orig_24h2 != NULL
				: COverlayContext_Present_orig != NULL;

			sprintf(startupMessage, "DWM LUT signatures: foundPresent=%d present24=0x%p presentLegacy=0x%p directFlip24=0x%p overlays=0x%p overlayTestMode=0x%p",
				foundPresent, COverlayContext_Present_orig_24h2, COverlayContext_Present_orig,
				COverlayContext_IsCandidateDirectFlipCompatbile_orig_24h2, COverlayContext_OverlaysEnabled_orig,
				g_pOverlayTestMode);
			LOG_ONLY_ONCE(startupMessage)

			if (foundPresent && g_demuraLoaded)

			{
				if (MH_Initialize() != MH_OK)
				{
					return FALSE;
				}
				if (!isWindows11_24h2 && !isWindows11_25h2)
				{
					if (MH_CreateHook((PVOID)COverlayContext_Present_orig, (PVOID)COverlayContext_Present_hook,
						(PVOID*)&COverlayContext_Present_orig) != MH_OK)
					{
						MH_Uninitialize();
						return FALSE;
					}
				}
				else
				{
					if (MH_CreateHook((PVOID)COverlayContext_Present_orig_24h2, (PVOID)COverlayContext_Present_hook_24h2,
						(PVOID*)&COverlayContext_Present_orig_24h2) != MH_OK)
					{
						MH_Uninitialize();
						return FALSE;
					}
				}

				if (!isWindows11_24h2 && !isWindows11_25h2 &&
					COverlayContext_IsCandidateDirectFlipCompatbile_orig != NULL)
					MH_CreateHook((PVOID)COverlayContext_IsCandidateDirectFlipCompatbile_orig,
								  (PVOID)COverlayContext_IsCandidateDirectFlipCompatbile_hook,
								  (PVOID*)&COverlayContext_IsCandidateDirectFlipCompatbile_orig);
				// Not on 25H2: its signature is a generic x64 prologue that matches many functions,
				// so the first hit is not reliably IsCandidateDirectFlipCompatible, and forcing an
				// unknown function to return false is unsafe. Composition is forced from outside instead.
				else if (isWindows11_24h2 &&
					COverlayContext_IsCandidateDirectFlipCompatbile_orig_24h2 != NULL)
					MH_CreateHook((PVOID)COverlayContext_IsCandidateDirectFlipCompatbile_orig_24h2,
						(PVOID)COverlayContext_IsCandidateDirectFlipCompatbile_hook_24h2,
						(PVOID*)&COverlayContext_IsCandidateDirectFlipCompatbile_orig_24h2);

				if (COverlayContext_OverlaysEnabled_orig != NULL)
					MH_CreateHook((PVOID)COverlayContext_OverlaysEnabled_orig, (PVOID)COverlayContext_OverlaysEnabled_hook,
						(PVOID*)&COverlayContext_OverlaysEnabled_orig);

				if (MH_EnableHook(MH_ALL_HOOKS) != MH_OK)
				{
					MH_Uninitialize();
					return FALSE;
				}
				LOG_ONLY_ONCE("DWM HOOK DLL INITIALIZATION. START LOGGING")

				// Disable DirectFlip/MPO by setting DWM's internal OverlayTestMode to 5
				if (g_pOverlayTestMode != NULL)
				{
					g_originalOverlayTestMode = *g_pOverlayTestMode;
					g_overlayTestModeSaved = true;
					*g_pOverlayTestMode = 5;
					LOG_ONLY_ONCE("Set OverlayTestMode global to 5 in DWM memory")
				}

				break;
			}
			return FALSE;
		}
	case DLL_PROCESS_DETACH:
		// Restore OverlayTestMode
		if (g_pOverlayTestMode != NULL && g_overlayTestModeSaved)
		{
			*g_pOverlayTestMode = g_originalOverlayTestMode;
		}
		MH_DisableHook(MH_ALL_HOOKS);
		for (int i = 0; i < 200 && g_inHook > 0; i++) Sleep(10);	// hooguit 2 s
		Sleep(100);
		MH_Uninitialize();
		UninitializeStuff();
		break;
	default:
		break;
	}
	return TRUE;
}
