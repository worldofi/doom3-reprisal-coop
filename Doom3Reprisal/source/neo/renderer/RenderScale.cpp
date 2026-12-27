// Resolution scaling for the scene. The normal window remains the target for HUD and GUI.
#include "sys/platform.h"
#include "renderer/tr_local.h"

idCVar r_resolutionScale( "r_resolutionScale", "100", CVAR_RENDERER | CVAR_ARCHIVE | CVAR_INTEGER,
	"Internal game scene resolution as a percentage of the window", 50, 200 );

namespace {
PFNGLGENFRAMEBUFFERSPROC genFramebuffers;
PFNGLDELETEFRAMEBUFFERSPROC deleteFramebuffers;
PFNGLBINDFRAMEBUFFERPROC bindFramebuffer;
PFNGLCHECKFRAMEBUFFERSTATUSPROC framebufferStatus;
PFNGLFRAMEBUFFERTEXTURE2DPROC attachTexture;
PFNGLFRAMEBUFFERRENDERBUFFERPROC attachRenderbuffer;
PFNGLGENRENDERBUFFERSPROC genRenderbuffers;
PFNGLDELETERENDERBUFFERSPROC deleteRenderbuffers;
PFNGLBINDRENDERBUFFERPROC bindRenderbuffer;
PFNGLRENDERBUFFERSTORAGEPROC storage;
PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC storageMS;
PFNGLBLITFRAMEBUFFERPROC blit;
GLuint resolved, multisampled, colorTexture, depthStencil, msColor, msDepthStencil;
int width, height, samples, limit;
bool active;

void FreeTargets() {
	if ( multisampled ) deleteFramebuffers( 1, &multisampled );
	if ( resolved ) deleteFramebuffers( 1, &resolved );
	if ( msColor ) deleteRenderbuffers( 1, &msColor );
	if ( msDepthStencil ) deleteRenderbuffers( 1, &msDepthStencil );
	if ( depthStencil ) deleteRenderbuffers( 1, &depthStencil );
	if ( colorTexture ) qglDeleteTextures( 1, &colorTexture );
	resolved = multisampled = colorTexture = depthStencil = msColor = msDepthStencil = 0;
	width = height = 0;
	active = false;
}

void AttachBuffer( GLuint &buffer, GLenum format, GLenum attachment, int count ) {
	genRenderbuffers( 1, &buffer );
	bindRenderbuffer( GL_RENDERBUFFER, buffer );
	if ( count > 1 ) storageMS( GL_RENDERBUFFER, count, format, width, height );
	else storage( GL_RENDERBUFFER, format, width, height );
	attachRenderbuffer( GL_FRAMEBUFFER, attachment, GL_RENDERBUFFER, buffer );
}

bool Allocate( int w, int h ) {
	FreeTargets();
	width = w;
	height = h;
	GLint boundTexture, boundRenderbuffer;
	qglGetIntegerv( GL_TEXTURE_BINDING_2D, &boundTexture );
	qglGetIntegerv( GL_RENDERBUFFER_BINDING, &boundRenderbuffer );

	genFramebuffers( 1, &resolved );
	bindFramebuffer( GL_FRAMEBUFFER, resolved );
	qglGenTextures( 1, &colorTexture );
	qglBindTexture( GL_TEXTURE_2D, colorTexture );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
	qglTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL );
	attachTexture( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTexture, 0 );
	AttachBuffer( depthStencil, GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL_ATTACHMENT, 0 );
	bool complete = framebufferStatus( GL_FRAMEBUFFER ) == GL_FRAMEBUFFER_COMPLETE;
	if ( complete && samples > 1 ) {
		genFramebuffers( 1, &multisampled );
		bindFramebuffer( GL_FRAMEBUFFER, multisampled );
		AttachBuffer( msColor, GL_RGBA8, GL_COLOR_ATTACHMENT0, samples );
		AttachBuffer( msDepthStencil, GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL_ATTACHMENT, samples );
		complete = framebufferStatus( GL_FRAMEBUFFER ) == GL_FRAMEBUFFER_COMPLETE;
	}
	qglBindTexture( GL_TEXTURE_2D, boundTexture );
	bindRenderbuffer( GL_RENDERBUFFER, boundRenderbuffer );
	bindFramebuffer( GL_FRAMEBUFFER, 0 );
	if ( !complete ) FreeTargets();
	return complete;
}

void Resolve( GLbitfield mask, int x, int y, int w, int h ) {
	// A blit also obeys the current light's scissor.
	qglPushAttrib( GL_SCISSOR_BIT );
	qglDisable( GL_SCISSOR_TEST );
	bindFramebuffer( GL_READ_FRAMEBUFFER, multisampled );
	bindFramebuffer( GL_DRAW_FRAMEBUFFER, resolved );
	blit( x, y, x+w, y+h, x, y, x+w, y+h, mask, GL_NEAREST );
	qglPopAttrib();
	bindFramebuffer( GL_READ_FRAMEBUFFER, resolved );
	bindFramebuffer( GL_DRAW_FRAMEBUFFER, multisampled );
}

// A scaled framebuffer blit into a multisampled window is illegal. Sample the
// resolved texture onto that window using the compatibility pipeline instead.
void PresentToMultisampleWindow( int x, int y, int w, int h ) {
	qglPushAttrib( GL_ALL_ATTRIB_BITS );
	for ( int i = glConfig.maxTextureUnits - 1; i >= 0; --i ) {
		qglActiveTextureARB( GL_TEXTURE0_ARB + i );
		qglDisable( GL_TEXTURE_2D );
		if ( glConfig.cubeMapAvailable ) qglDisable( GL_TEXTURE_CUBE_MAP_ARB );
		if ( glConfig.texture3DAvailable ) qglDisable( GL_TEXTURE_3D );
	}
	qglEnable( GL_TEXTURE_2D );
	qglBindTexture( GL_TEXTURE_2D, colorTexture );
	qglTexEnvi( GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE );
	qglDisable( GL_VERTEX_PROGRAM_ARB );
	qglDisable( GL_FRAGMENT_PROGRAM_ARB );
	qglDisable( GL_STENCIL_TEST );
	qglDisable( GL_SCISSOR_TEST );
	qglDisable( GL_DEPTH_TEST );
	qglDisable( GL_ALPHA_TEST );
	qglDisable( GL_BLEND );
	qglDisable( GL_CULL_FACE );
	qglColorMask( GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE );
	qglViewport( x, y, w, h );
	const GLenum matrices[] = { GL_TEXTURE, GL_PROJECTION, GL_MODELVIEW };
	for ( int i = 0; i < 3; ++i ) {
		qglMatrixMode( matrices[i] );
		qglPushMatrix();
		qglLoadIdentity();
	}
	qglBegin( GL_QUADS );
	qglTexCoord2f( 0, 0 ); qglVertex2f( -1, -1 );
	qglTexCoord2f( 1, 0 ); qglVertex2f(  1, -1 );
	qglTexCoord2f( 1, 1 ); qglVertex2f(  1,  1 );
	qglTexCoord2f( 0, 1 ); qglVertex2f( -1,  1 );
	qglEnd();
	for ( int i = 2; i >= 0; --i ) {
		qglMatrixMode( matrices[i] );
		qglPopMatrix();
	}
	qglPopAttrib();
}
}

void R_InitRenderScale() {
#define LOAD(var, name) var = reinterpret_cast<decltype(var)>( GLimp_ExtensionPointer( name ) )
	LOAD( genFramebuffers, "glGenFramebuffers" );
	LOAD( deleteFramebuffers, "glDeleteFramebuffers" );
	LOAD( bindFramebuffer, "glBindFramebuffer" );
	LOAD( framebufferStatus, "glCheckFramebufferStatus" );
	LOAD( attachTexture, "glFramebufferTexture2D" );
	LOAD( attachRenderbuffer, "glFramebufferRenderbuffer" );
	LOAD( genRenderbuffers, "glGenRenderbuffers" );
	LOAD( deleteRenderbuffers, "glDeleteRenderbuffers" );
	LOAD( bindRenderbuffer, "glBindRenderbuffer" );
	LOAD( storage, "glRenderbufferStorage" );
	LOAD( storageMS, "glRenderbufferStorageMultisample" );
	LOAD( blit, "glBlitFramebuffer" );
#undef LOAD
	limit = samples = 0;
	if ( !genFramebuffers || !deleteFramebuffers || !bindFramebuffer || !framebufferStatus ||
		 !attachTexture || !attachRenderbuffer || !genRenderbuffers || !deleteRenderbuffers ||
		 !bindRenderbuffer || !storage || !storageMS || !blit ) return;
	GLint size = 0, viewport[2] = {};
	qglGetIntegerv( GL_MAX_RENDERBUFFER_SIZE, &size );
	qglGetIntegerv( GL_MAX_VIEWPORT_DIMS, viewport );
	qglGetIntegerv( GL_SAMPLES, &samples );
	limit = Min( Min( size, glConfig.maxTextureSize ), Min( viewport[0], viewport[1] ) );
}

void R_DiscardNativeScaleTargets() {
	if ( resolved && r_resolutionScale.GetInteger() == 100 ) FreeTargets();
}

void R_FreeRenderScale() {
	FreeTargets();
	limit = 0;
}

bool R_BindScaledScene( int &w, int &h ) {
	const int percent = r_resolutionScale.GetInteger();
	if ( percent == 100 || limit <= 0 ) {
		if ( resolved ) FreeTargets();
		return false;
	}
	const float factor = Min( percent * 0.01f, float( limit ) / Max( w, h ) );
	int sw = Max( 1, idMath::Ftoi( w * factor + 0.5f ) );
	int sh = Max( 1, idMath::Ftoi( h * factor + 0.5f ) );
	if ( sw == w && sh == h ) return false;
	if ( width != sw || height != sh ) {
		if ( !Allocate( sw, sh ) ) {
			common->Warning( "Unable to allocate %dx%d scene target; restoring native resolution", sw, sh );
			r_resolutionScale.SetInteger( 100 );
			return false;
		}
		common->Printf( "Scene resolution: %dx%d -> %dx%d (%d%%, %d MSAA samples)\n", sw, sh, w, h, percent, samples );
	}
	bindFramebuffer( GL_FRAMEBUFFER, multisampled ? multisampled : resolved );
	qglDrawBuffer( GL_COLOR_ATTACHMENT0 );
	qglReadBuffer( GL_COLOR_ATTACHMENT0 );
	w = sw;
	h = sh;
	active = true;
	return true;
}

void R_ReadSceneBuffer( GLbitfield mask, int x, int y, int w, int h ) {
	if ( active && multisampled ) Resolve( mask, x, y, w, h );
	qglReadBuffer( active ? GL_COLOR_ATTACHMENT0 : GL_BACK );
}

void R_PresentScaledScene( int x, int y, int w, int h ) {
	if ( multisampled ) {
		Resolve( GL_COLOR_BUFFER_BIT, 0, 0, width, height );
		bindFramebuffer( GL_FRAMEBUFFER, 0 );
		PresentToMultisampleWindow( x, y, w, h );
	} else {
		qglPushAttrib( GL_SCISSOR_BIT );
		qglDisable( GL_SCISSOR_TEST );
		bindFramebuffer( GL_DRAW_FRAMEBUFFER, 0 );
		blit( 0, 0, width, height, x, y, x+w, y+h, GL_COLOR_BUFFER_BIT, GL_LINEAR );
		qglPopAttrib();
		bindFramebuffer( GL_FRAMEBUFFER, 0 );
	}
	active = false;
}
