import { ComponentFixture, TestBed } from '@angular/core/testing';

import { UpdateComponent } from './update.component';
import { AppModule } from '../../app.module';
import { SystemApiService } from '../../services/system.service';
import { HttpErrorResponse, HttpEvent, HttpEventType } from '@angular/common/http';
import { Subject } from 'rxjs';
import { ToastrService } from '@openng/ngx-toastr';

describe('UpdateComponent', () => {
  let component: UpdateComponent;
  let fixture: ComponentFixture<UpdateComponent>;

  beforeEach(() => {
    TestBed.configureTestingModule({
      imports: [AppModule]
    });
    fixture = TestBed.createComponent(UpdateComponent);
    component = fixture.componentInstance;
    fixture.detectChanges();
  });

  it('should create', () => {
    expect(component).toBeTruthy();
  });

  it('clears progress on failure, displays the server error and allows retry', () => {
    const api = TestBed.inject(SystemApiService);
    const errors = vi.spyOn(TestBed.inject(ToastrService), 'error').mockImplementation(() => undefined as any);
    const upload = new Subject<HttpEvent<string>>();
    const send = vi.spyOn(api, 'performWWWOTAUpdate').mockReturnValue(upload);
    const file = new File(['abc'], 'www.bin');
    const event = { files: [file] };
    component.otaWWWUpdate(event);
    upload.next({type: HttpEventType.UploadProgress, loaded: 2});
    expect(component.websiteUpdateProgress).toBe(66);
    component.otaWWWUpdate(event);
    expect(send).toHaveBeenCalledTimes(1);
    upload.error(new HttpErrorResponse({ status: 400, error: 'Invalid AxeOS SPIFFS image' }));
    expect(errors).toHaveBeenCalledWith('Invalid AxeOS SPIFFS image');
    expect(component.websiteUpdateProgress).toBeNull();
    component.otaWWWUpdate(event);
    expect(send).toHaveBeenCalledTimes(2);
    vi.restoreAllMocks();
  });
});
